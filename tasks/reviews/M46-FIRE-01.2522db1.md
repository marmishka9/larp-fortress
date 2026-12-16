# Critic report — `M46-FIRE-01`

- task: `M46-FIRE-01`
- commit: `d8223276..2522db1` (`2522db1` — «M46-FIRE-01: filled damp+fuel bench,
  O(1) index, invalid temp guard, probabilistic ignition»; parent по
  `.git/logs/HEAD:346`)
- zone: `src/world/fire/**`, `tests/world/fire/**`
- date: `2026-12-16`
- critic: `critic`

Ограничение контура: в этом запуске `shell` запрещён, поэтому `git show
2522db1`, `git diff --stat` и повторный прогон сборки/тестов недоступны. Код
проверен чтением файлов зоны (`src/world/fire/fire_system.{hpp,cpp}`,
`tests/world/fire/test_fire*.cpp`), факты сборки/тестов/бенча взяты из evidence
`tasks/evidence/M46-FIRE-01.fix.{build,test,bench}.log`, состав коммита — из
`.git/logs/HEAD:346`. Evidence проверок собраны на `fix`-снимке до коммита;
отдельного zone-лога и отчёта кодера (`AGENTS.md` §10) в `tasks/` нет.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | `3–5 улучшений, обоснованы` | выполнено | Пять улучшений в зоне: вероятностное мягкое воспламенение + конвекция (`fire_system.cpp:658-693`), тушение/firebreak с `DouseResult` (`:353-417`), `burn_hazard_repeat_ticks = 0` opt-in (`hpp:201-206`, `.cpp:570-587`), O(1) `SlotMap` для `damp_`/`tile_fuel_` (`:268-333`, `hpp:435-453`), нормализация `kInvalidTemperatureDk` (`:57-62`, `:387`, `:649`). Численные дефолты теперь обоснованы в `hpp:170-184` (0.5 → 0.75 при перегреве 1000 dk, потолок 0.833; вверх 0.5 → 0.75). Оговорка: отчёт кодера по §10 в дереве не лежит. |
| 2 | `детерминизм и бюджет` | выполнено | Добавлен perf-тест `world_fire: 10k burning with filled damp and fuel fit 10 ms Debug` (`test_fire.cpp:283-368`): 16384 `tile_fuel_` через `set_tile_fuel()`, 16384 `damp_` через `douse(...,2.0)`, 10k горящих, 30 тиков, порог 10,0 мс Debug / 1,0 мс Release (`NDEBUG`) / 100 мс под санитайзерами. В `bench.log:24-28` — `10k filled damp+fuel avg 7.494 ms, p95 7.778 ms (budget 10.0 ms)`, `All tests passed (57136 assertions in 24 test cases)`, rc 0. Старый тест вернул Debug-бюджет 10,0 мс (`test_fire.cpp:271-272`). Стохастические сценарии проверяются по фиксированному диапазону seed на статистический инвариант/направление (`test_fire_suppression.cpp:105-159`, `:308-353`), поведение при `flammability == 1` и `0` детерминировано. |
| 3 | `старые тесты` | выполнено | `fix.test.log`: `ctest -R fire` → `1/1 world_fire ... Passed 4.30 sec`, rc 0; `fix.bench.log`: `57136 assertions in 24 test cases`. Файлы `test_fire.cpp`, `test_fire_wind.cpp`, `test_fire_suppression.cpp` на месте, ассерты M9/M46 не удалены и не ослаблены. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | `4` | Все возражения прошлого ревью по коду закрыты: заполненный perf-тест есть и проходит с p95 7,778 < 10 мс; `kInvalidTemperatureDk` нормализуется helper'ом во всех путях (`conduct`, `raise_temperature`, `ignite`, `source_dk`, `neighbour_dk`, `douse`, `extinguish`); `douse_with_result` различает `Invalid/Disabled/Full/Saturated`, `douse(1.0)` при дефолтах тушит без остатка, `douse(2.0)` оставляет 1.0 firebreak; надбавки перегрева/конвекции асимптотические `g/(1+g)`, при `flammability < 1` шанс не насыщается единицей. Мелочи: устаревшие комментарии про binary search/«отсортированный» (`hpp:123-125`, `fire_system.cpp:11-13`), `burnout()` пишет в событие сырой `tile.temperature_dk` (`:960-962`; достижимо только force-ignite с `fuel == 0` и `kInvalidTemperatureDk`, т.к. `raise_temperature` на первом тике после сгорания не выполняется). |
| tests | `5` | Закрыты все дыры прошлого ревью: заполненный `damp_`/`tile_fuel_` perf-тест с печатью avg/p95 и проверкой сохранности списков (`test_fire.cpp:366-367`), `invalid_temperature_tile_does_not_auto_ignite` (`test_fire_suppression.cpp:238-263`), `douse reports limit and saturation results` на `max_damp_tiles`/`douse_max_water` (`:265-306`), `opt-out multipliers restore the M9 spread behaviour` (`:308-353`), плюс сильные регрессии на repeat-очередь и `douse→ignite`. |
| zone | `4` | Прочитанные файлы только в `src/world/fire/**` и `tests/world/fire/**`; `include/contracts/world.hpp` следов M46 (`Douse`, `damp_`, `kFireMaxDampTiles`) не содержит. `git diff --stat` и zone-check лог недоступны (shell запрещён), поэтому 4, а не 5. |
| need | `3` | D-005 сохраняет `douse()` как полезный API, но потребителя (`sim`/health/UI, приказ «тушить» и цена воды) по-прежнему нет — для игрока это инфраструктура, а не механика. |
| loop/balance | `3` | Огонь больше не симптоматически детерминирован: при `flammability < 1` перегрев даёт асимптотическую надбавку (0.5 → 0.75), пожар может не разгореться/заглохнуть; вниз идёт тяжелее (`convective_down_factor = 0.5`), вверх — легче. Но `douse(1.0)` при дефолтах всё ещё не оставляет firebreak, а приказа «тушить» и цены воды в sim нет. |
| ux/clarity | `4` | `DouseResult` объясняет отказ вместо молчаливого `false`; разница `douse(1.0)`/`douse(2.0)` явно описана (`hpp:333-337`) и покрыта тестом; обработка `kInvalidTemperatureDk` объяснена в комментариях. Осталась мелкая неточность: `hpp:57` «при flammability = 1 поведение прежнее» не учитывает, что `convective_down_factor = 0.5` теперь снижает шанс вниз и при `flammability == 1`. |

## code

```text
[minor] src/world/fire/fire_system.cpp:11-13 + fire_system.hpp:123-125 — устаревшие
  комментарии: «топливо тайла ищется binary search по отсортированному списку» и
  «Список разреженный и отсортированный по slot»; код теперь dense-вектор +
  SlotMap (открытая адресация). Через 6 месяцев это сбивает при правке
  `lookup_tile_fuel`/`damp_water_at` и при выборе между hash и sorted-vector.
  Поправить на «dense + SlotMap, O(1) поиск».

[minor] src/world/fire/fire_system.hpp:57 — «при flammability = 1 поведение
  прежнее (шанс всё равно 1)» неверно для вертикального вниз: `convective_down_factor`
  = 0.5 умножает шанс и при flammability = 1 (`fire_system.cpp:689`). Сценарий:
  читатель считает, что вниз при flammability 1 огонь идёт 100%, и пишет тест
  на 1 тик; фактически бросок с шансом 0.5. Уточнить формулировку: «прежнее
  для надбавки перегрева/вверх; вниз масштабируется down_factor».

[minor] src/world/fire/fire_system.cpp:949-963 — `burnout()` кладёт в
  `BurnedOut`/`Collapsed` сырой `tile.temperature_dk` без
  `normalize_temperature_dk`. Сценарий: тайл с `kInvalidTemperatureDk`,
  force-ignite и `set_tile_fuel(...,0)` выгорает на первом тике до
  `raise_temperature`, и потребитель события получает `temperature_dk = 65535`
  как «6553,4 K». Нормализовать, как в `extinguish()` (`:936`).

[minor] tasks/M46/fire_free.yaml:20-30 + tasks/evidence/M46-FIRE-01.fix.*.log —
  в yaml `critic.verdict: needs work`, `critic.report` указывает на старый
  `950533a`, `evidence` перечисляет старые `*.worktree.log`; новые логи названы
  `fix`, а не `<sha>` (`2522db1`) и не перечислены в yaml. Отчёт кодера
  (`AGENTS.md` §10) в дереве отсутствует. Оркестратору обновить yaml и
  переименовать/добавить логи с `<sha>` (README evidence, правило 2).

[minor] tests/world/fire/test_fire.cpp:283-368 — perf-тест заполненного
  сценария проверяет только Debug-ветку (в evidence нет NDEBUG-прогона), а
  маржа p95 7.778 против 10.0 мс — 22%. На нагруженном CI Debug-прогон может
  флакать; при следующем перф-проходе снять Release-лог (порог 1.0 мс) или
  вынести perf-порог в один helper, чтобы не дублировать три копии замера.

зона: по прочитанным файлам ok — `src/world/fire/fire_system.{hpp,cpp}` и
  `tests/world/fire/test_fire*.cpp`; `include/contracts/world.hpp` не содержит
  следов M46. `git diff --stat` и zone-check лог не проверить: shell запрещён.
тесты: ok — закрыты заполненный бенч, `kInvalidTemperatureDk`, лимиты
  `max_damp_tiles`/`douse_max_water`, opt-out множителей, repeat-очередь,
  `douse→ignite`.
риски: `damp_`/`tile_fuel_` теперь O(1) на поиск, но `evaporate_damp()` —
  линейный проход по всем 16k мокрых тайлов каждый шаг даже при одном пожаре;
  `transfer`: SlotMap растёт до 2× от числа записей без shrink после испарения
  (память ≤ ~0.8 МБ на два списка — приемлемо); `material()` по-прежнему отдаёт
  указатель в `by_material_`, который может быть перевыделен при появлении
  нового материала (старое замечание, вне диффа).
```

## design

```text
[minor] Дефолтный баланс тушения: `douse(1.0)` тушит тайл и не оставляет
  firebreak (всю воду съедает `douse_extinguish_water = 1.0`), поэтому игрок,
  потративший воду на горящий тайл, сразу видит возврат огня с соседа. Разница
  `douse(1.0)` vs `douse(2.0)` описана в заголовке, но в API/UI не выражена как
  «потушить» vs «залить». Альтернатива: зафиксировать в отдельной задаче
  приказ sim «тушить» с выбором «потушить/залить» и ценой воды; до этого дефолт
  не трогать.

[minor] Вероятностное воспламенение теперь может заглохнуть само, но дефолтная
  надбавка перегрева `ignition_heat_gain = 2.0` при повторном броске каждый тик
  всё равно даёт 0.75 на шаг — для склада дерева это практически неизбежное
  выгорание, если пожар не отсечь водой/стеной. Альтернатива: при подключении
  заказа «тушить» дать игроку читаемый сигнал (красный/горячий тайл, цена
  секции firebreak) и проверить время до выгорания этажа в сценарии симуляции,
  а не только юнит-тестом.

нужность: средняя — D-005 сохраняет `douse()` как API и требует opt-in
  repeat; код и перф готовы, но в петле игрока механика пока не участвует, пока
  нет приказа «тушить» в sim/UI.
игровой цикл: усиливает «защити» — firebreak, тушение с причиной отказа,
  нормальный повтор ожога; «исследуй» и решения игрока в минуту не добавлены.
баланс: перегрев/конвекция стали вероятностными и асимптотическими (пожар может
  заглохнуть), вниз огонь идёт тяжелее; дыры прошлого ревью по детерминизму
  закрыты; `douse(1.0)` всё ещё без firebreak; лимит `kFireMaxDampTiles = 16384`
  мал для большого мира, но `DouseResult::Full` теперь различим вызывающим.
фан: руками игрока по-прежнему ничего не делается — API готов для выбора «залить
  проход / отрезать секцию», для решений в минуту нужен приказ пожарной команде
  и стоимость воды/времени.
упростить: дублирующийся замер avg/p95 в трёх perf-тестах вынести в локальный
  helper (меньше копипаста при смене бюджета); smoke-факторы можно не трогать до
  рендера дыма.
выбросить: ничего нового из этого коммита; до появления потребителя `douse()`
  не добавлять новых полей в `FireOptions` (сейчас уже 8 полей тушения).
```

## verdict

`approve`

Блокер прошлого ревью закрыт: заполненный perf-тест (`16384 damp` через
`douse` + `16384 tile_fuel` через `set_tile_fuel`, 10k горящих, 30 тиков, p95
7.778 мс при бюджете 10.0 мс Debug / 1.0 мс Release) есть и проходит в
`tasks/evidence/M46-FIRE-01.fix.bench.log`; `kInvalidTemperatureDk`
нормализуется, `douse_with_result`/`DouseResult` и семантика `douse(1.0)`/`2.0`
покрыты тестами, надбавки перегрева/конвекции вероятностные и не насыщают шанс
единицей при `flammability < 1`.

## actions

1. Оркестратору обновить `tasks/M46/fire_free.yaml`: `critic.verdict: approve`,
   `critic.report: tasks/reviews/M46-FIRE-01.2522db1.md`, `evidence` на
   `M46-FIRE-01.fix.{build,test,bench}.log` (или переименовать их в
   `M46-FIRE-01.2522db1.*.log`), `state: done`; приложить отчёт кодера по
   `AGENTS.md` §10.
2. В отдельной мелкой задаче (или следующем заходе в зоне) поправить
   устаревшие комментарии: `fire_system.cpp:11-13` и `fire_system.hpp:123-125`
   (binary search/отсортированный → dense + SlotMap O(1)), `fire_system.hpp:57`
   (уточнить про `convective_down_factor` при `flammability == 1`), и
   нормализовать `tile.temperature_dk` в событиях `burnout()`
   (`fire_system.cpp:960-962`).
3. Отдельной задачей подключить `douse()`/`DouseResult` к приказу sim «тушить»
   с ценой воды и выбором «потушить/залить» (иначе фича не входит в петлю
   игрока); вместе с ней снять Release-лог перф-теста заполненного сценария и
   проверить время тушения/испарения 16k мокрых тайлов при 1000 жителях.

## evidence

- `tasks/evidence/M46-FIRE-01.fix.build.log` — rc 0, команда
  `cmake --build build/tasks/M46-FIRE-01 --target world_fire world_fire_tests -j 2`,
  собраны `fire_system.cpp.o`, `test_fire.cpp.o`, `test_fire_wind.cpp.o`,
  `test_fire_suppression.cpp.o`, `libworld_fire.a`, `world_fire_tests`; взято
  как доказательство сборки, заново не перезапускалось (shell запрещён).
- `tasks/evidence/M46-FIRE-01.fix.test.log` — rc 0, `ctest -R fire
  --output-on-failure` → `1/1 world_fire ... Passed 4.30 sec`; взято как
  доказательство прохождения старых и новых тестов.
- `tasks/evidence/M46-FIRE-01.fix.bench.log` — rc 0, `ctest -R '^world_fire$' -V`:
  `10k tiles avg 6.187 ms, p95 6.221 ms (budget 10.0 ms)`, `10k filled
  damp+fuel avg 7.494 ms, p95 7.778 ms (budget 10.0 ms)`, `wind+smoke avg
  6.710 ms, p95 6.933 ms (budget 10.0 ms)`, `All tests passed (57136 assertions
  in 24 test cases)`. Использовано для закрытия acceptance «детерминизм и
  бюджет».
- `.git/logs/HEAD:346` — `2522db14cbd0c58d58e7676154e2efa56b3d0571` =
  «M46-FIRE-01: filled damp+fuel bench, O(1) index, invalid temp guard,
  probabilistic ignition», parent `d8223276ac...`.
- `tasks/M46/fire_free.yaml` — задача, зона, acceptance; `docs/design/DECISIONS.md:72-89`
  — D-005 (repeat opt-in, `douse()` освобождает слот); `docs/PERFORMANCE.md:41`
  — бюджет огня и дыма 1,0 мс.
- Заново **не** запускал: `shell` в этом контуре запрещён; `git diff/stat`,
  сборка, `ctest` и повторный бенч не выполнялись. Проверка кода — по чтению
  `src/world/fire/fire_system.{hpp,cpp}`, `tests/world/fire/test_fire*.cpp`,
  `include/contracts/world.hpp`, `include/contracts/core.hpp`.
