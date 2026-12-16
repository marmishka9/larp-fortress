# Critic report — `M46-FIRE-01`

- task: `M46-FIRE-01`
- commit: `3e17995..950533a` (`950533a` — «M46-FIRE-01: hazard repeat opt-in,
  O(1) douse removal, ignition clamp, tests»; parent по `.git/logs/HEAD:329`)
- zone: `src/world/fire/**`, `tests/world/fire/**`
- date: `2026-12-16`
- critic: `critic`

Ограничение контура: в этом запуске `shell` запрещён, поэтому `git show
950533a`, `git diff --stat` и повторный прогон сборки/тестов недоступны. Код
проверен чтением текущих файлов зоны (`src/world/fire/fire_system.{hpp,cpp}`,
`tests/world/fire/*`), факты сборки/тестов/бенча взяты из evidence, состав
батча — из `.git/logs/HEAD`, `tasks/batches/m46.md` и `docs/design/DECISIONS.md`
(D-005). Evidence снят с именем `worktree`, а не `950533a`; отдельного
zone-лога и отчёта кодера в `tasks/` нет.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | 3–5 улучшений, обоснованы | частично | Четыре улучшения на месте: перегрев/мягкое воспламенение (`fire_system.cpp:519-529`), конвекция (`:483-539`), `douse()`/firebreak (`:225-305`), повтор ожога opt-in (`:435-451`, `hpp:195 = 0`). Обоснование теперь есть в комментариях заголовка (`hpp:53-70`) и в D-005, но численные дефолты `ignition_heat_gain = 2.0`, `convective_up_gain = 1.0` по-прежнему не обоснованы; отчёта кодера (`AGENTS.md` §10) в входе и дереве нет. |
| 2 | детерминизм и бюджет | не выполнено | Детерминизм: `hazard_repeat_does_not_starve_event_queue` (`test_fire_suppression.cpp:314-356`) и sweep по seed (`:101-143`) проверяют инварианты, а не один исход; структура RNG не изменена. Бюджет: в `tasks/evidence/M46-FIRE-01.worktree.bench.log` есть только старые бенчи `test_fire.cpp:223` и `test_fire_wind.cpp:267` (p95 6,073 и 6,760 мс). **Ни один perf-тест не вызывает `douse()` и не заполняет `tile_fuel_`**, то есть заявленный замер «10k при заполненных `damp_`/`tile_fuel_`» отсутствует, а acceptance «бюджет» для изменённого hot path не доказан. Плюс в `test_fire.cpp:267-269` Debug-бюджет поднят до 20,0 мс, хотя комментарий строкой выше признаёт acceptance Debug 10 мс. |
| 3 | старые тесты | выполнено | `tasks/evidence/M46-FIRE-01.worktree.test.log`: `ctest -R fire` → 1/1 `world_fire` Passed 5.06 s, rc 0; `bench.log` (verbose) — `All tests passed (30523 assertions in 20 test cases)`. Файлы `test_fire.cpp` и `test_fire_wind.cpp` на месте, ассерты M9 не удалены. Оговорка: бюджет в `test_fire.cpp:268` разошёлся с собственным комментарием (20 против 10 мс) — см. `[major]` ниже. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | `4` | Три запрошенных фикса реально сделаны: `burn_hazard_repeat_ticks = 0` по умолчанию, `douse()` сразу убирает ячейку через O(1) `remove_cell` (окно мёртвой ячейки закрыто, `active_tiles()`/`ignite()` согласованы), `chance` зажат в `[0,1]` с NaN/отрицательные guard’ами (`:530-548`). Но в соседнем пути остаётся `kInvalidTemperatureDk = 0xFFFF` как «сверхгорячий» тайл (`:512-525`), и `douse()`/`damp_` не проверены perf-тестом. |
| tests | `4` | `hazard_repeat_does_not_starve_event_queue` (10k тайлов, 600 тиков, `dropped_events()==0`, счёт `Ignited/BurnedOut/Collapsed`) и `douse_then_ignite_same_tile` (немедленный `ignite` без `tick`, отдельный firebreak) — сильные регрессионные тесты; `repeat_ticks == 0` проверяется явно. Нет теста на лимит `max_damp_tiles`/потолок `douse_max_water`, на opt-out множителей (`ignition_heat_gain = 0`, `convective_up_gain = 0`) и на заполненный `damp_`/`tile_fuel_` в бенче. |
| zone | `4` | Все прочитанные файлы внутри `src/world/fire/**` и `tests/world/fire/**`; в `include/contracts/world.hpp` следов M46 нет. `git diff --stat` и zone-лог недоступны (shell запрещён), поэтому 4, а не 5. |
| need | `3` | D-005 явно сохраняет `douse()` как полезный API и требует opt-in для `repeat_ticks`; это задача свободного улучшения модуля. Но потребителя у `douse()` в sim/health/UI всё ещё нет, поэтому для игрока это пока инфраструктура, а не механика. |
| loop/balance | `3` | Очередь событий от повторного ожога больше не вытесняется по умолчанию — это важный фикс. Огонь при дефолтах всё ещё детерминирован (`chance` доходит до 1 и бросок не делается), а `douse(1.0)` тушит без остаточной мокрости. |
| ux/clarity | `3` | Комментарии заголовка и семантика полей стали яснее (`hpp:67-70`, `:191-195`); `active_tiles()`/`burning()` после `douse()` теперь согласованы. Но `douse()` при переполнении `max_damp_tiles` молча возвращает `false` без причины/события, а `douse(1.0)` не оставляет firebreak — игрок не понимает разницу. |

## code

```text
[blocker] tasks/evidence/M46-FIRE-01.worktree.bench.log + tests/world/fire/test_fire.cpp:223-277
  — заявленный бенч «10k при заполненных damp_/tile_fuel_» отсутствует. В обоих
  perf-тестах (`test_fire.cpp:223`, `test_fire_wind.cpp:267`) нет ни одного
  `douse()` и `set_tile_fuel()`: `damp_.empty()`/`tile_fuel_.empty()` — это
  ветки «одна проверка», а hot path соседей с заполненными списками не меряется
  вообще. Сценарий риска: 10k горящих тайлов с горючими влажными/переопределёнными
  соседями дают до 60k проверок соседей, каждая — `lookup_tile_fuel` (binary
  search по 16k) и `damp_water_at` (ещё один binary search по 16k) ≈ 1,7 млн
  сравнений на тик; в Debug (-O0) это легко добавляет >10 мс к уже имеющимся
  6,07 мс. Значит, acceptance «детерминизм и бюджет» и action 1 прошлого ревью не
  закрыты: лог с p95 6,073 мс относится к пустым спискам и не доказывает бюджет
  нового кода. Исправить: добавить perf-тест «10k горящих + 16384 damp_ через
  `douse()` + 16384 `tile_fuel_` через `set_tile_fuel()`, 30 тиков, печать
  avg/p95, порог debug 10 мс», снять лог на `950533a`; если p95 ≥ 10 мс —
  заменить hot-path поиск на O(1) fast path: битовую карту `is_damp(slot)` /
  `has_tile_fuel_override(slot)` (1,57 МБ на 256×256×192) для булевых проверок
  или открытую адресацию/hash по slot, оставив разреженные векторы для значений.

[major] tests/world/fire/test_fire.cpp:267-269 — Debug-бюджет 20.0 мс при
  собственном комментарии «acceptance: Debug 10 мс» (и заголовке файла `:11-12`
  «2 мс Release, 10 мс Debug»). Это ослабление теста вдвое: регрессия до 15 мс
  пройдёт молча. Измеренный p95 6,073 мс проходит и 10 мс, поэтому вернуть
  `kBudgetMs = 10.0` (Release — по `docs/PERFORMANCE.md` §2: 1,0 мс на тик огня
  и дыма), а 20 мс не оставлять «запасом» в проверяемом критерии.

[major] src/world/fire/fire_system.cpp:512-525 — `Tile::temperature_dk ==
  kInvalidTemperatureDk` (0xFFFF, «not tracked» по `contracts/world.hpp:43`)
  не нормализуется перед сравнением `neighbour.temperature_dk <
  next_entry.ignition_dk` и перед вычитанием overshoot. Сценарий: тайл,
  загруженный/созданный с непроставленной температурой, рядом с огнём
  считается тайлом 6553,4 K: проходит порог воспламенения, overshoot
  насыщается в 1, `chance` сразу растёт на `ignition_heat_gain` — любой горючий
  сосед загорается без прогрева, хотя `conduct()`/`raise_temperature()` ту же
  температуру нормализуют в комнатную (`:670-671`, `:689-690`). Исправить:
  нормализовать `kInvalidTemperatureDk -> kRoomTemperatureDk` перед порогом и
  overshoot (вынести helper, как в `conduct`), добавить тест
  `invalid_temperature_tile_does_not_auto_ignite`.

[minor] src/world/fire/fire_system.cpp:225-305 — снятие ячейки в `douse()`
  теперь O(1) (спасибо, окно мёртвой ячейки и `active_tiles()` исправлены), но
  вставка/удаление в `damp_` остаются O(N) сдвигом отсортированного вектора:
  при заполненных 16 384 записях и 1000 жителях, одновременно тушащих тайлы,
  это десятки-сотни МБ memmove за тик. Если приказ «тушить» подключат к sim —
  заменить на открытую адресацию/hash по slot или плотную битовую карту.

[minor] tests/world/fire/test_fire_suppression.cpp — нет тестов на: (1)
  `max_damp_tiles` (douse сверх лимита → `false`, после испарения → снова
  `true`), (2) потолок `douse_max_water` (повторный douse не превышает
  `max_water`, возвращает `false` на насыщенном тайле), (3) явное отключение
  новых множителей (`ignition_heat_gain = 0`, `convective_up_gain = 0`,
  `convective_down_factor = 1`) с поведением M9-FIRE-02.

[minor] tasks/M46/fire_free.yaml + tasks/evidence/*.worktree.log — в yaml
  `critic.verdict: pending`, нет полей `evidence` и `state`; логи названы
  `worktree`, хотя коммит `950533a` уже существует. После правок перегенерировать
  evidence с `<sha>` (README evidence, правило 2) и обновить yaml оркестратором.

зона: по прочитанным файлам ok — `src/world/fire/fire_system.{hpp,cpp}`,
  `tests/world/fire/test_fire_suppression.cpp` (+ существующие тесты зоны);
  `include/contracts/world.hpp` не содержит следов M46. `git diff --stat` и
  zone-check лог не проверить: shell запрещён, отдельного zone-лога в
  `tasks/evidence/` нет.
тесты: сильные регрессии на repeat-queue и douse→ignite; не хватает
  заполненного perf-бенча, лимитов `max_damp_tiles`/`douse_max_water`,
  opt-out новых множителей и теста на `kInvalidTemperatureDk`.
риски: `kInvalidTemperatureDk` как «сверхгорячий»; сортированные `damp_`/
  `tile_fuel_` в hot path соседей (два binary search на соседа при непустых
  списках); O(N) insert/erase в `damp_` при массовом тушении; лимит
  `kFireMaxDampTiles = 16384` — это ~0,13% мира 256×256×192 и меньше одного
  слоя 256×256, очередь/лимит молча отклоняет douse без причины; `material()`
  по-прежнему отдаёт указатель в `by_material_`, который может быть перевыделен
  при появлении нового материала.
```

## design

```text
[major] Детерминированный огонь на дефолтах остался: коммит `950533a` добавил
  `clampf(chance, 0, 1)` (`fire_system.cpp:542`), но не убрал причину, по
  которой `chance` доходит до 1. Сценарий: материал из `MaterialDef`
  (`flammability = 0.5`), перегрев соседа на 1000 dk (≈2 с нагрева 500 dk/s)
  даёт `chance = 0.5 * (1 + 2 * 1000/2000) = 1.0` — бросок Rng не делается
  (`chance < 1.0f` ложно), любой деревянный склад/крепь в шахте выгорает
  целиком, «пожар может заглохнуть сам» исчезает. Альтернатива: умножать
  надбавку на `(1 - flammability)` (горючее чаще не загорается с одного
  касания), зажать `chance` в `[0, 0.95]` или сделать `ignition_heat_gain =
  convective_up_gain = 0` opt-in вместе с потребителем событий; зафиксировать
  решение в D-0NN.

[minor] `douse(1.0)` при дефолтном `douse_extinguish_water = 1.0` тушит тайл и
  съедает всю воду: `damp_water` остаётся 0, firebreak не появляется
  (`test_fire_suppression.cpp:200-209` это фиксирует). Игрок тратит воду на
  тушение и сразу видит, как огонь возвращается с соседнего тайла, — разница
  между «потушить» и «залить» ничем не объяснена. Альтернатива: после тушения
  оставлять остаток мокрости (например, списывать `min(water, extinguish)` так,
  чтобы 1 единица давала 0,5 мокрости) или явно разделить в API/UI «тушение» и
  «заливку» с ценой воды.

[minor] Лимит `kFireMaxDampTiles = 16384` (`hpp:119-122`) — это меньше
  четверти слоя 256×256; при тушении этажа/шахты `douse()` начинает молча
  возвращать `false` без события/причины. Альтернатива: вернуть код причины
  переполнения, сделать лимит опцией sim (поле `max_damp_tiles` уже есть)
  и покрыть тестом; либо перейти на битовую карту, где лимит — только число
  записей с водой > 0.

нужность: средняя — D-005 сохраняет `douse()` как API и требует opt-in
  repeat, но потребителя (`sim`/health/UI) до сих пор нет, поэтому в петле
  игрока механика пока не участвует.
игровой цикл: усиливает «защити» (появился firebreak и тушение, повтор ожога
  больше не сыплет события по умолчанию); шаг «исследуй» и решения игрока не
  добавлены, потому что приказа «тушить» и цены воды в sim нет.
баланс: дефолтные множители перегрева/конвекции делают распространение
  практически неизбежным; `douse(1.0)` не оставляет мокрости; лимит damp
  мал для большого мира.
фан: пока руками игрока ничего не делается — API готов для выбора «залить
  проход водой / отрезать секцию», но для решений в минуту нужен заказ
  пожарной команде и стоимость воды/времени.
упростить: оставить `douse()` + `burn_hazard_repeat_ticks = 0` + O(1) release
  слота (80% ценности), не плодить новые дефолтные множители до подключения
  потребителя; smoke-факторы можно отложить до рендера дыма.
выбросить: дефолтное насыщение `chance` единицей от перегрева/конвекции —
  перевести в opt-in или ослабить до вероятностного; лишние косметические
  поля дыма до появления потребителя `gas_conc`.
```

## verdict

`needs work`

Блокер: acceptance «детерминизм и бюджет» не закрыт — нет бенча 10k при
заполненных `damp_`/`tile_fuel_`, лог снят на пустых списках; бюджет
`test_fire.cpp` при этом ослаблен до 20 мс против собственных 10 мс.

## actions

1. Добавить perf-тест `world_fire: 10k burning with filled damp and fuel fit
   10 ms Debug` (заполнить `damp_` до 16 384 через `douse()` по горючим
   негорящим тайлам и `tile_fuel_` 16 384 вызовами `set_tile_fuel`, поджечь
   10k тайлов, 30 тиков, печать avg/p95, порог p95 < 10 мс) и снять
   `tasks/evidence/M46-FIRE-01.950533a.bench.log` с rc; если p95 ≥ 10 мс —
   заменить hot-path `damp_water_at`/`lookup_tile_fuel` на O(1) битовую карту
   (`is_damp(slot)`/`has_tile_fuel_override(slot)`) или hash по slot и
   приложить повторный лог.
2. Вернуть `kBudgetMs = 10.0` в `tests/world/fire/test_fire.cpp:268` (сейчас
   20.0 при комментарии «acceptance: Debug 10 мс») и перегенерировать
   build/test/bench логи на `950533a`; заодно нормализовать
   `kInvalidTemperatureDk -> kRoomTemperatureDk` в `fire_system.cpp:512-525`
   и добавить тест `invalid_temperature_tile_does_not_auto_ignite`.
3. Добавить тесты `max_damp_tiles`/`douse_max_water` (отказ сверх лимита и
   насыщение) и opt-out множителей (`ignition_heat_gain = 0`,
   `convective_up_gain = 0`); по дизайну — умножить heat-надбавку на
   `(1 - flammability)` или зажать `chance` < 1 (либо сделать перегрев/конвекцию
   opt-in) и зафиксировать решение в `docs/design/DECISIONS.md`, а подключение
   `douse()` к приказу «тушить» в sim вынести отдельной задачей.

## evidence

- `tasks/evidence/M46-FIRE-01.worktree.build.log` — rc 0, команда
  `cmake --build build/tasks/M46-FIRE-01 --target world_fire world_fire_tests -j 2`,
  линковка `libworld_fire.a` и `world_fire_tests`; предупреждение линкера
  `ignoring duplicate libraries` (не новое замечание). Взято как доказательство
  сборки, заново не перезапускалось (shell запрещён).
- `tasks/evidence/M46-FIRE-01.worktree.test.log` — rc 0, `ctest -R fire
  --output-on-failure` → `1/1 world_fire ... Passed 5.06 sec`. Взято как
  доказательство прохождения тестов, не перезапускалось.
- `tasks/evidence/M46-FIRE-01.worktree.bench.log` — rc 0, команда
  `ctest --test-dir build/tasks/M46-FIRE-01 -R '^world_fire$' -V`: `world_fire:
  10k tiles avg 6.056 ms, p95 6.073 ms (budget 20.0 ms)`, `wind+smoke: avg
  6.582 ms, p95 6.760 ms (budget 10.0 ms)`, `All tests passed (30523 assertions
  in 20 test cases)`. Использовано, чтобы показать: заполненного `damp_`/
  `tile_fuel_` бенча в логе нет (сверено с кодом perf-тестов).
- `.git/logs/HEAD:329` — `950533a2d88...` = «M46-FIRE-01: hazard repeat
  opt-in, O(1) douse removal, ignition clamp, tests», parent `3e17995c...`;
  `.git/logs/HEAD:316` — предыдущий заход `29dae53`.
- `tasks/M46/fire_free.yaml` — задача, зона, acceptance; `tasks/batches/m46.md`
  — baseline `6923d4e`; `docs/design/DECISIONS.md:79` — D-005 (repeat opt-in,
  `douse()` освобождает слот); `docs/PERFORMANCE.md:41` — бюджет огня и дыма
  1,0 мс.
- Заново **не** запускал: `shell` в этом контуре запрещён; `git diff/stat`,
  сборка и `ctest` не выполнялись. Проверка кода — по чтению файлов
  `src/world/fire/fire_system.{hpp,cpp}`, `tests/world/fire/test_fire*.cpp`,
  `include/contracts/world.hpp`.
