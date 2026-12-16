# Critic report — `M47-ECON-TRADE-01`

- task: `M47-ECON-TRADE-01`
- commit: `77c94a9^..77c94a9` (`git show --stat 77c94a9`: 8 файлов, +701/−25)
- zone: `["src/economy/trade/**", "tests/economy/trade/**"]`
- date: `2026-12-16`
- critic: `critic`

Дифф проверен по `git show 77c94a9`: `src/economy/trade/trade.cpp` (+141/−…),
`src/economy/trade/trade.hpp` (+45), `tests/economy/trade/CMakeLists.txt` (+1),
`tests/economy/trade/test_trade.cpp` (+5/−3 — только перф-порог 100×100),
`tests/economy/trade/test_trade_offers.cpp` (новый, 421 строка) и три
evidence-лога в `tasks/evidence/`. `include/contracts/**` и `data/schema/**` не
тронуты (grep по новым полям/методам в `include/contracts` пуст). То, что
`delay_caravan`/`stall_days`/`max_delay_days` уже пришли из `M47-ECON-LATE`
(`587f3be`), в этом диффе не дублируется: изменения `robbery_chance` — только
вынос тела в `robbery_chance_for`, плюс `#include <cmath>`, офферы и
`advance_day` для declined/expired.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | §7.1: TradeContract defaults: accepted=true, declined=false, negotiated=false; existing trade tests pass without changes | выполнено (с оговоркой) | Флаги добавлены в конец `TradeContract` с дефолтами `trade.hpp:284-290`; тест `test_trade_offers.cpp:103-121` проверяет дефолты и что старый контракт (Purchase) по-прежнему выполняется через `advance_progress`/`claim`. Оговорка: существующий `test_trade.cpp:318-325` всё же изменён — перф-бюджет 100×100 ужесточён (Debug 10→0.2, Release 5→0.2); это не ослабление и требуется acceptance #6, но см. code/minor про Release-запас. Поведенческие старые тесты (`test_trade.cpp`, `test_trade_graph.cpp`) не менялись и зелёные (evidence test.log, 3/3). |
| 2 | §7.1: accept_contract(id, now, deadline_days) переводит offer -> accepted с deadline = now + deadline_days*1200 и false для accepted/declined/completed/claimed/expired; deadline_days санитизируется, negotiated вычитает negotiate_deadline_penalty_days (минимум 0); decline_contract(id) — open offer -> declined без изменения репутации и без ContractFailed, повторный false, accepted/completed/claimed не отменяются; истёкший unaccepted offer в advance_day помечается declined без штрафа и события | выполнено | `trade.cpp:633-663` (`accept_contract`: проверка accepted/declined/completed/claimed/failed, `deadline != 0 && now >= deadline` → false, negotiated вычитает penalty с полом 0, насыщение Tick `max_tick - now`), `:665-678` (`decline_contract`: без репутации/события), `:978-992` (`advance_day`: неакцептированный оффер по `now >= deadline` → `declined = true`, `continue`; принятый → `fail_contract`). Тесты `test_trade_offers.cpp:123-200` (deadline 1000+4*1200, повтор, negotiated→3 дня, 0 дней→deadline==now, `max_days` без переполнения, expired/declined/completed/claimed/failed → false) и `:202-268` (decline без реп/события, повтор false, accepted/completed/claimed не отменяются, истечение оффера → declined без штрафа, accepted по дедлайну → failed −0.20 + событие). Tick = `uint64_t` (`contracts/core.hpp:44`), переполнения в тесте `max_days` нет. |
| 3 | §7.1: negotiate_contract(id) ровно один раз на оффер: reward.count = min(255, ceil(count*(1+negotiate_reward_bonus))), репутация фракции -negotiate_reputation_cost, negotiated=true; повторный/принятый/отклонённый -> false без изменения награды и репутации | выполнено | `trade.cpp:680-713`: проверка accepted/declined/completed/claimed/failed/negotiated, `ceil(count*(1+bonus))` с капом 255, стоимость санитизируется (≤0/NaN/inf → 0), `apply_reputation(faction, -cost)`, `negotiated = true`. Тесты `test_trade_offers.cpp:270-338`: 4→5 (`ceil(4*1.25)`), 3→4, 250→255, реп −0.02, повтор false без изменений, после accept торг false, declined false, нулевые/NaN/отрицательные кнобы. Мелочь про `float`-ceil при ненулевом, но не 0.25 бонусе — code/minor. |
| 4 | §7.1: delay_caravan(id, days): EnRoute караван приходит не раньше eta_tick + stall_days*1200, на суточном шаге late_days == stall_days; NPC/не-EnRoute/превышение max_delay_days -> false и late_days не меняется; late_days > 0 бьёт по репутации только при linked_contract != 0 и contract.faction == caravan.faction (npc_delayed_caravan_keeps_reputation) | выполнено (не дублировано; реализация из `M47-ECON-LATE`/`587f3be`) | Реализация `trade.cpp:433-445` (`delay_caravan`), `:463-468` (`eta_ticks_remaining` с `stall_days`), `:964-966` (прибытие по `eta_tick + stall_days*1200`), `:872-892` (штраф только `linked_contract != 0`, `linked_caravan == caravan.id`, `faction == caravan.faction`, при открытом контракте и без `deadline_hit`, кап 0.30). В этом диффе к зоне `delay` добавлены только тесты `test_trade_offers.cpp:390-421` (после прибытия delay false, `stall_days`/`late_days` не меняются; `max_delay_days = 0` → false, опоздания нет). Существующие `test_trade.cpp:658-724, 748-826` покрывают NPC (`npc_late_caravan_keeps_reputation`), кап 3, дни=0, после прибытия, чужую фракцию, достижимость `late_days == stall_days` на суточном шаге, отсутствие двойного штрафа с дедлайном. |
| 5 | §7.1: robbery_chance_for(kind, guard, cargo_units) совпадает с robbery_chance(caravan) на всех профилях; guard >= guard_required -> 0; cargo_units=0 даёт базовый шанс; cargo_units=capacity умножает на (1+cargo_risk_weight); NaN/отрицательные -> 0; trade_perf: 100 караванов × 100 дней <= 0.2 мс/день Debug; evidence build/test/bench приложены | выполнено | `trade.cpp:546-576`: `robbery_chance_for` — единственная реализация, `robbery_chance` (`:578-583`) делегирует в неё при `EnRoute` (дрейф исключён by construction); guard_required==0 или guard>=guard_required → 0; `clamp_unit` санитизирует NaN/отрицательные/±inf `cargo_units` в 0 и зажимает >capacity в 1; `raw_weight` зажат в [0, `kMaxCargoRiskWeight`]; `!(chance > 0)` → 0 (закрывает NaN). Тест `test_trade_offers.cpp:340-388`: на всех 3 профилях сравнение с `robbery_chance(caravan)` для guard 0..guard_required и cargo 0/half/full (допуск 1e-6), guard≥required→0, 0→base>0, full==base*(1+0.5), NaN/−5→base (т.е. санитизация cargo_units→0), 2×capacity→full. Интерпретация «NaN/отрицательные -> 0» — как `cargo_units`→0 (а не шанс→0), это явно записано в шапке `trade.hpp:411-417` и совпадает с формулировкой спеки в контексте `cargo_units`. Перф: `test_trade.cpp:282-326` (100×100, порог 0.2 мс/день, passed в evidence test.log) и `trade_perf` 1000×200 p95 0.0745 мс < 0.30 (Debug-допуск D-023) < 0.2, граф p95 0.0648 < 2.00 (bench.log:23-25); evidence build rc 0, test rc 0 3/3, bench rc 0. |
| — | Формально не входит в yaml этой задачи, но проверено по запросу: лимиты ≤3 оффера / срок жизни 4 дня | вне зоны задачи | В `src/economy/trade/**` этих кнобов нет и быть не должно (`kMaxOpenOffers`/`kOfferLifetimeDays` — `src/main.cpp`/M47-MAIN-01, спека §4/§7.3). Grep по `src/` на `kMaxOpenOffers|kOfferLifetimeDays` — 0 совпадений; `accept_contract`/`declare_contract`/`negotiate_contract`/`robbery_chance_for` в `src/main.cpp` тоже пока не вызываются. Модуль даёт только механику срока оффера (`deadline` + `advance_day`), лимит 3 и 4 дня должна закрыть задача интеграции; если M47-MAIN-01 не войдёт в батч, эти пределы не проверяются нигде. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | Все переходы оффера корректны и атомарны (при `false` состояние не меняется): `accept_contract`/`decline_contract`/`negotiate_contract` проверяют все терминальные флаги, `advance_day` снимает истёкший оффер без штрафа и события, принятый по дедлайну падает как раньше; `fail_contract`/`claim`/`fulfill_contract`/`begin_arrival` научены уважать `declined`/`!accepted`, так что оффер нельзя «завершить» или «получить» в обход. `robbery_chance`/`robbery_chance_for` сведены к одной функции, NaN/переполнение/кап закрыты. Минусы — краевые, не ломающие acceptance: `float`-`ceil` в negotiate, отсутствие проверки истёкшего срока в `negotiate_contract` (нет `now`), коллизия `deadline = now + 0` с сентинелом `deadline == 0` («без срока») при `now == 0`. |
| tests | 4 | 421 строка новых тестов покрывает каждый пункт acceptance с границами: 0/1 день после торга, `UINT32_MAX` дней, `ceil(3*1.25)` и кап 255, NaN/отрицательные кнобы, все 3 профиля × guard 0..required × 0/half/full груз, NaN/−5/2×capacity, non-EnRoute и `max_delay_days = 0`. Не хватает: вызовов на несуществующий id, торга по просроченному несметённому офферу, теста точности `ceil` при бонусе не 0.25; перф-число 100×100 не видно в evidence (`ctest` без `-V`). |
| zone | 5 | Все правки в `src/economy/trade/**`, `tests/economy/trade/**` и `tasks/evidence/**` (логи — ожидаемый артефакт проверок); `include/contracts/**` и `data/schema/**` не тронуты, `tests/economy/trade/CMakeLists.txt` в зоне. `tasks/M47/econ_trade.yaml` кодер не трогал (верно — зона оркестратора), но поля `evidence`/`critic` и `state: done` для закрытия ещё не заполнены. |
| need | 4 | Закрывает ключевую часть «торговли» по D-014: без флагов оффера и accept/decline/negotiate `TradeSystem` не умеет предложение, награду и отказ, а M46-модули риска/рынка не имеют API для оффера. Самостоятельно для игрока изменений = 0 (нет вызывающих в `src/main.cpp`), ценность появится в M47-MAIN-01/UI-01 — это осознанная параллельная нарезка, а не лишний код. |
| loop/balance | 4 | Усиливает шаг «торговля»: выбор принять/отклонить/выторговать + бесплатное истечение 4-дневного оффера снимают «обязательность» и дают темп-решение; `robbery_chance_for` даёт основу для показа риска охраны. Числа из спеки/D-014 (0.25 награды, 0.02 реп., −1 день, один раз), «одной кнопки» нет: торг по Freight (путь 3 дня) оставляет ровно 3 дня срока — любой шторм = провал −0.20, т.е. риск остаётся. Дублирования с фоновыми поставками караванов нет. |
| ux/clarity | 4 | Заголовки/комментарии в `trade.hpp` описывают семантику каждого метода, флаги, санитизацию и формулу; тесты разбиты по темам и объясняют края. Шероховатости: `float`-`ceil` без оговорки о точности, асимметрия «accept проверяет срок, negotiate — нет», ужесточённый Release-порог в `test_trade.cpp` без комментария, evidence назван `.worktree` при существующем `77c94a9`. |

## code

```text
[minor] src/economy/trade/trade.cpp:690-702 — `negotiate_contract` считает
  `ceil` в `float`: `ceil(static_cast<float>(count) * (1.0f + bonus))`. При
  дефолтном `0.25f` (точно представимом) ошибки нет, но при другом кнобе
  из диапазона §4 (например `bonus = 0.1f`, `count = 10`) `1.0f + 0.1f`
  ≈ 1.1000000238, произведение ≈ 11.000000238 → `ceil` = 12 вместо
  ожидаемых 11. Считать в double:
  `std::ceil(static_cast<double>(count) * (1.0 + static_cast<double>(bonus)))`
  (и `std::ceil` вернуть double) — «дважды цены» на ровной границе не будет.

[minor] src/economy/trade/trade.cpp:680-713 vs :644 — `accept_contract`
  отказывает офферу с `deadline != 0 && now >= deadline`, а
  `negotiate_contract` (и `decline_contract`) не проверяют срок вовсе, т.к.
  у них нет `now`. Сценарий: оффер с `deadline = D` ещё не сметён
  `advance_day`, игрок жмёт `B` между тиками — награда вырастает,
  репутация фракции списывается на 0.02, а на ближайшем `advance_day` оффер
  помечается `declined` и исчезает: игрок заплатил репутацией за
  несуществующее предложение. В темпе main офферы создаются и сметаются на
  границе суток, поэтому окно узкое/скорее недостижимо, но API допускает
  расхождение. Либо добавить `Tick now` в `negotiate_contract` и проверять
  `deadline != 0 && now >= deadline` до изменения награды/репутации (сигнатура
  внутренняя, не frozen-контракт), либо явно проверять срок в
  `accept/negotiate_trade_contract` в M47-MAIN-01; тест — торг по
  просроченному несметённому офферу возвращает false и не меняет реп.

[minor] src/economy/trade/trade.cpp:647-660 — `accept_contract` после
  negotiated вычитает penalty с полом 0; при `deadline_days == 1` и
  `now == 0` `deadline = now + 0 = 0`, а `deadline == 0` во всей системе
  означает «без срока» (advance_day:982 пропускает). То есть контракт,
  принятый с нулевым остатком срока в тике 0, не истечёт никогда. В main
  `now` начинается не с 0/передаётся 4 дня, поэтому сейчас не воспроизводится;
  чтобы не оставлять мину, при `days == 0` ставить `deadline = max(now, 1)`
  (или документировать, что 0 дней — это «без срока», и запретить).

[minor] tests/economy/trade/test_trade.cpp:318-325 — ужесточение перф-порога
  100×100 сделано как `#if sanitizers 5.0 #else 0.2`; принятый в Release
  порог 5.0 стал 0.2 без требования acceptance (в yaml сказано «≤ 0.2 мс/день
  Debug»), и измерение — среднее по дням без p95, так что на загруженном
  CI-раннере (18 кодеров) тест может мигнуть там, где раньше был запас.
  Оставить 0.2 для Debug/по–acceptance, для Release дать запас (например 2.0)
  и/или мерить p95 как в `trade_perf`; заодно печатать/снимать в evidence
  фактический `ms/day` (`ctest -V`), сейчас worktree.test.log без `-V` числа
  не показывает.

[minor] tests/economy/trade/test_trade_offers.cpp — нет тестов на: вызовы
  accept/decline/negotiate с несуществующим id (0/999) → false; торг по
  просроченному, но ещё не сметённому офферу; `accept_contract` по офферу
  с `deadline == 0` (без срока) проходит; `negotiated` остаётся true после
  `accept_contract`; точность `ceil` при `bonus != 0.25` (см. minor выше).

зона: ok — src/economy/trade/{trade.cpp,trade.hpp},
  tests/economy/trade/{CMakeLists.txt,test_trade.cpp,test_trade_offers.cpp},
  tasks/evidence/M47-ECON-TRADE-01.worktree.{build,test,bench}.log;
  include/contracts/** и data/schema/** не тронуты (в diff только 8 файлов,
  grep новых полей в contracts пуст). Замечание оркестратору (не кодера):
  tasks/M47/econ_trade.yaml ещё state: draft и без полей evidence/critic/
  report-записи — для DoD/--strict их надо заполнить; лимиты ≤3 оффера и
  4 дня не в этой зоне (M47-MAIN-01, в src/main.cpp их сейчас grep 0).
тесты: ok — evidence worktree.test.log rc 0, 3/3 passed (`economy_trade`
  0.41 s, `trade` 0.02 s, `trade_perf` 0.38 s), команда `ctest -R
  'trade|economy_trade'` шире yaml (`-R trade`), покрывает те же 3 теста.
  Не перезапускал: evidence зелёный и снят после сборки (build 22:16:11,
  test 22:17:09, bench 22:17:10, commit 22:17:24). Чего не хватает — см.
  minor по тестам и строке про Release-порог/пробелы в evidence.
риски: (а) у accept_contract/negotiate_contract/decline_contract/
  robbery_chance_for пока нет ни одного вызывающего в src/main.cpp (grep 0):
  до M47-MAIN-01 и панели T вся механика — мёртвый API, а лимиты «≤3
  оффера / 4 дня» не реализованы нигде; если main-задача не в том же батче,
  acceptance этих пределов не покрыт; (б) соглашение «deadline == 0 значит
  без срока» хрупкое — любой новый вызывающий с `now == 0` и 0 днями получит
  вечный контракт; (в) `negotiate_contract` без проверки срока может списать
  репутацию за истекающий оффер, если main будет звать его до `advance_day`;
  (г) `float`-ceil при тюнинге `negotiate_reward_bonus`; (д) trade_perf
  Debug-порог 0.30 (D-023), а yaml-строка говорит 0.2 — фактический p95
  0.0745 эмпирически проходит обе, но формально порог шире; (е) evidence
  называется `.worktree`, хотя задача уже закоммичена как `77c94a9`.
```

## design

```text
[minor] Торг по Freight (путь 3 дня, срок оффера 4 дня) при
  negotiate_deadline_penalty_days = 1 оставляет deadline = now + 3 дня, т.е.
  ровно день планового прибытия. Любая задержка бурей (+1 день) превращает
  контракт в провал по дедлайну (−0.20 реп.), а не в «опоздание» (−0.05):
  begin_arrival видит deadline_hit и пропускает штраф за опоздание. Это
  следствие принятых чисел D-014/§4 (спека прямо говорит «>1 — Freight-
  контракт невыполним»), но в панели T стоит показывать предупреждение
  «после торга запас 0 дней»/погоду, иначе выбор B на Freight читается как
  ловушка; альтернатива — при торге не резать срок ниже `route_days + 1`
  отдельной записью решения, если decision-critic сочтёт нужным.

нужность: средняя — сама по себе это инфраструктура для M47-MAIN-01/UI-01 (в
  src/main.cpp вызовов ещё нет), но без неё торговля в витрине остаётся
  декорацией, а M46-ручки риска/рынка не имеют API оффера.
игровой цикл: усиливает шаг «торговля» (принять/отклонить/выторговать,
  награда фиксируется на оффере, отказ/истечение бесплатны) и готовит
  «оборону» (риск охраны через robbery_chance_for в панели); «исследуй/
  добудь/построй» не трогает; с фоновыми поставками караванов не дублирует.
баланс: торг +25% награды за −0.02 реп. и −1 день ровно один раз на оффер —
  понятная сделка, не бесконечный кран; бесплатный отказ и истечение 4 дней
  снимают штраф за ожидание; охрана и риск по-прежнему считаются той же
  формулой, что и в пути (дубля чисел нет). Риск «одной кнопки» — только
  полная охрана за 4 еды при избытке еды (принятый риск D-014, не эта
  задача).
фан: у игрока появляются 2–3 решения на оффер (сейчас принять / ждать
  лучший / торговать и потерять день и реп.) и видимый срок 4 дня; ручной
  работы станет больше только после панели T, пока это API.
упростить: в диффе срезать нечего — 140 строк ровно закрывают acceptance;
  единственное, что можно убрать, — отдельный `float`-путь в `ceil`
  (заменить на double) и повтор проверки флагов через маленький helper
  `is_open_offer(contract)`, чтобы accept/decline/negotiate/advance_day не
  разъезжались при добавлении нового флага.
выбросить: ничего; новые виды контрактов, ручной buy/sell и тюнинг чисел
  rightly вне рамок (спека §6).
```

## verdict

`approve` — блокеров и major нет; minor'ы (double-`ceil`, проверка срока в
`negotiate_contract`, коллизия `deadline == 0` при `now == 0`, Release-запас
100×100 и видимость числа в evidence, пара недостающих границ в тестах) не
ломают acceptance и закрываются короткой правкой/следующим проходом.

## actions

1. `src/economy/trade/trade.cpp:690-702`: перевести расчёт
   `ceil(count * (1 + bonus))` в `double` и добавить в
   `tests/economy/trade/test_trade_offers.cpp` тест
   `negotiate_contract_uses_double_ceil` на `bonus = 0.1f, count = 10 → 11`
   и на границу `count = 4, bonus = 0.25f → 5`.
2. `src/economy/trade/trade.cpp:680-713`: согласовать сроки с
   `accept_contract:644` — либо добавить `Tick now` в `negotiate_contract` и
   возвращать `false` при `deadline != 0 && now >= deadline` до изменения
   награды/репутации, либо зафиксировать проверку срока на стороне
   `M47-MAIN-01`; при `days == 0` в `accept_contract:647-660` не оставлять
   `deadline == 0` («без срока») при `now == 0`; покрыть тестом
   `negotiate_expired_unswept_offer_is_rejected`.
3. `tests/economy/trade/test_trade.cpp:318-325` + evidence: оставить 0.2 для
   Debug, вернуть запас для Release (например 2.0) и/или мерить p95;
   переснять evidence с `ctest -V` (видно `ms/day` 100×100) как
   `tasks/evidence/M47-ECON-TRADE-01.77c94a9.{build,test,bench}.log`; в
   `tasks/M47/econ_trade.yaml` оркестратору заполнить `evidence`/`critic`/
   `state` и проверить, что `kMaxOpenOffers = 3`/`kOfferLifetimeDays = 4`
   закрыты в `M47-MAIN-01` (в этом диффе их нет).

## evidence

- `tasks/evidence/M47-ECON-TRADE-01.worktree.build.log` — rc 0, 22:16:11,
  `cmake --build build/tasks/M47-ECON-TRADE-01 --target economy
  economy_trade economy_trade_tests trade_perf -j 2` (шире yaml: добавлен
  `economy` и без `configure-task.sh`), собраны `trade.cpp`,
  `test_trade_offers.cpp`, все 3 бинаря; взят как есть, не перезапускал.
- `tasks/evidence/M47-ECON-TRADE-01.worktree.test.log` — rc 0, 22:17:09,
  `ctest --test-dir build/tasks/M47-ECON-TRADE-01 -R 'trade|economy_trade'
  --output-on-failure`: 3/3 passed (`economy_trade` 0.41 s, `trade`
  0.02 s, `trade_perf` 0.38 s), снят после сборки; взят как есть.
- `tasks/evidence/M47-ECON-TRADE-01.worktree.bench.log` — rc 0, 22:17:10,
  `trade_perf`: 1000 караванов / 200 дней, p50 0.0661, p95 0.0745, max
  0.0808 ms/day (Debug-бюджет 0.30 по D-023; значение < 0.2 из acceptance);
  граф 1000/32 p95 0.0648 < 2.00; `ok`. Взят как есть.
- `git show 77c94a9 --stat` и diff `src/economy/trade/{trade.hpp,trade.cpp}`,
  `tests/economy/trade/{CMakeLists.txt,test_trade.cpp}` — объём и зона,
  сверка реализации с acceptance/D-014.
- `tests/economy/trade/test_trade_offers.cpp:1-421`,
  `tests/economy/trade/test_trade.cpp:282-326, 630-844` — покрытие и
  границы; `tests/economy/trade/trade_perf.cpp:106-188` — бюджеты.
- `docs/design/m47-trade-market.md` (§1–§4, §7.1), `docs/design/DECISIONS.md`
  (D-014, D-016, D-023), `tasks/M47/econ_trade.yaml`, `tasks/reviews/
  M47-ECON-LATE.587f3be.md` (контекст уже сданного `delay_caravan`).
- `grep src/` — `kMaxOpenOffers`/`kOfferLifetimeDays`/`accept_contract`/
  `negotiate_contract`/`robbery_chance_for` в `src/main.cpp` отсутствуют;
  `grep include/contracts/` — новых полей/методов нет.
- build/test/bench заново не запускал: evidence зелёный, снят после сборки и
  соответствует диффу; shell в сессии нестабилен (часть команд —
  `permission rejected`), поэтому опирался на reading + `git show`.
