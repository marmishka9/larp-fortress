# Critic report — `M47-ECON-LATE`

- task: `M47-ECON-LATE`
- commit: `587f3be` (HEAD; baseline не проверял shell'ом — см. evidence)
- zone: `src/economy/**`, `tests/economy/**`
- date: `2026-12-16`
- critic: `critic`

Shell в этой сессии заблокирован (`permission rejected`), поэтому
`git diff --stat 587f3be^..587f3be` / `git status` не запускались. Проверял
текущее дерево зоны (HEAD = `587f3be`) чтением/грепом, task yaml, D-014,
предыдущий отчёт `M46-ECON-01.e884932.md` и evidence-логи. Изменения
обнаружены только в `src/economy/{market,trade,factions}/**` и
`tests/economy/{market,trade}/**`; в `src/main.cpp` по-прежнему нет
`MarketSystem`/`FactionSystem` и вызовов `delay_caravan` (grep — 0
совпадений), `trade_system_` живёт на старом API. В
`include/contracts/economy.hpp` нет новых полей (`delay`/`stall`/
`late_reputation`/`cargo_risk`/`volatility` — grep 0), т.е. контракт не
тронут.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | штраф репутации за опоздание либо доведён до достижимого ETA-события, либо удалён/зафиксирован как осознанный opt-in API решением decision-critic (запись D-0NN) | выполнено | D-014 (`docs/design/DECISIONS.md:171-179`) принят и фиксирует `delay_caravan` в бурю/снег (+1 день, кап 3, только `linked_contract != 0`, NPC не штрафуется). В коде `trade.cpp:432-444` (`delay_caravan`: EnRoute / `days != 0` / `linked_contract != 0` / кап `max_delay_days = 3`), проверка прибытия `eta_tick + stall_days * день` (`trade.cpp:872-875`), учёт в `eta_ticks_remaining` (`:457-468`). Тест `delay_caravan makes late penalty reachable in daily tempo` (`test_trade.cpp:746-797`) на суточном шаге получает `late_days == 1`, репутация `-0.05`, `price_factor == 0.85`; NPC/кап/`days == 0`/после прибытия → `false` без изменения состояния. |
| 2 | численное обоснование констант дописано в market.hpp/trade.hpp/factions.hpp: cargo_risk_weight=0.5, late_reputation_penalty=0.05/max=0.30, kVolatilitySpreadGain=1.5 | выполнено | `market.hpp:189-209` (CV ~0.05–0.10 → 1.075–1.15, cap 2.0 при vol 0.6667, `kMaxVolatility` — только clamp; `static_assert(kHalfSpread*kMaxSpreadFactor < 1)`), `trade.hpp:313-337` (0.5 → +50% при потолке 2×; 0.05/0.30 = 6 дней; кап задержки 3), `factions.hpp:184-194` (база 0.5, +0.5/день при реп. 100, до +0.875/день в союзе). Оговорка: фраза `trade.hpp:334` «3 дня на рейс при сроке контракта 4 дня оставляют один день запаса до провала» арифметически неверна — см. code/minor. |
| 3 | тесты `cargo_risk_weight_cap_above_one` (>1.0 → множитель ровно 2.0) и `history_ring_wraps_40_days` (среднее/vol по 14 последним при 40 записанных днях) | выполнено | `tests/economy/trade/test_trade.cpp:630-654`: `weight = 5.0` → `full_chance == empty * 2.0` (и `< max_robbery`, т.е. не общий потолок), совпадение с `cargo_risk_weight = kMaxCargoRiskWeight` (`1.0`) в пределах `1e-6`. `tests/economy/market/test_market_analytics.cpp:173-236`: 40 дней, проверяет `history[0] == series[39]`, `history[29] == series[10]`, ручное среднее и CV по дням 26..39, `cv < kMaxVolatility`, и 30-дневное среднее по 10..39. Оба входят в зелёный `ctest` (evidence 5/5). |
| 4 | подключение MarketSystem/FactionSystem к src/main.cpp и спред в данные котировки — отдельной задачей integrator (не в этой зоне); старые тесты зелёные | выполнено (с оговоркой) | В `src/main.cpp` нет `MarketSystem`/`FactionSystem`/`delay_caravan`; `trade_system_` не менялся. Evidence test.log: rc 0, 5/5 passed (`economy_factions`, `economy_market`, `economy_trade`, `trade`, `trade_perf`), снят после build (21:47:38 > 21:46:27), не устаревший. Оговорка: follow-up `tasks/M47/main_trade.yaml` существует и покрывает рынок/офферы/бурю, но в goal явно «без FactionSystem», а `depends_on` не содержит `M47-ECON-LATE`; отдельной задачи на `FactionSystem` в `tasks/M47/*.yaml` нет (D-014 тоже выводит его «вне рамок»). Нужно решение оркестратора/запись в DECISIONS, а не правка кодера. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | Клампинг `cargo_risk_weight` корректен, включая NaN/отрицательные (`trade.cpp:561-566`); `delay_caravan` проверяет EnRoute/`days != 0`/`linked_contract != 0`/кап без частичного изменения состояния; двойной штраф закрыт (`contract_open && !deadline_hit`, `:780-800`) и покрыт тестом; проверка «караван игрока» теперь сверяет обратную ссылку `linked->linked_caravan == caravan.id` (`:782-783`), что закрывает прошлый major. Минусы: `update_world_pos` (`:705-723`) не учитывает `stall_days` — в дни задержки рисует караван уже на посту; `delay_caravan` не перерезервирует слот прибытия; комментарий про «один день запаса» неверен. |
| tests | 4 | Все требуемые тесты acceptance на месте и с хорошими границами (5.0/1.0/0.0/-3.0; 40 дней и 14/30-окна; NPC/кап/`days=0`/после прибытия; двойной штраф). Нет теста на `max_delay_days = 0` (отключение, документированное в `trade.hpp:335`), на несуществующий id, на `world_pos`/слот при задержке. |
| zone | 4 | Файлы в заявленной зоне `src/economy/**` + `tests/economy/**`, контракт и схемы не тронуты (по чтению/грепу; `git diff --stat` был недоступен). Но глоб `src/economy/**` пересекается с зонами `M47-ECON-TRADE-01` (`src/economy/trade/**`) и `M47-ECON-MARKET-01` (`src/economy/market/**`), обе с `parallel_safe: true` — это нарушение «зоны не пересекаются» на уровне нарезки задач, отдать оркестратору/reviewer. |
| need | 4 | Задача закрывает обязательные actions прошлого ревью: делает штраф опоздания достижимым в суточном темпе (D-014), дописывает числа, добавляет недостающие тесты. Для игрока пока 0 изменений (всё ждёт `M47-MAIN-TRADE`), но это явно вынесено из зоны задачи. |
| loop/balance | 3 | По достижимости: `delay_caravan` даёт реальный ETA-сдвиг, двойной штраф с дедлайном снят. В живой петле механика ещё не включена (main не зовёт `delay_caravan`); при `max_delay_days = 3` реальный потолок штрафа в суточном темпе −0.15, а `max = 0.30` (6 дней) недостижим, и 3 дня задержки при route 1 дне/сроке 4 дня приходят ровно в тик дедлайна → провал −0.20, а не штраф опоздания (это совпадает со спекой §7.3 «3 дня гарантированно валят контракт», но не с комментарием в коде). |
| ux/clarity | 4 | Комментарии подробные и с формулами/числами, `kMaxVolatility` честно отделён от предела спреда, для `cargo_risk_weight` и `late_reputation_penalty` указаны примеры. Минусы: неверная фраза «оставляют один день запаса», не отмечена недостижимость cap 0.30 при капе 3, evidence назван `.worktree` вместо `.587f3be`. |

## code

```text
[minor] src/economy/trade/trade.hpp:333-337 — «3 дня на рейс при сроке
  контракта 4 дня оставляют один день запаса до провала» неверно: при
  route.days == 1 (Pack) и сроке 4 дня 3 дня задержки дают прибытие ровно в
  тик дедлайна; в advance_day караваны обрабатываются раньше контрактов,
  begin_arrival видит deadline_hit (now >= deadline), пропускает штраф, а
  цикл контрактов сразу делает fail_contract (−0.20). Это совпадает со
  спека §7.3 line 86 («3 — три дня бури гарантированно валят контракт»),
  значит комментарий противоречит и арифметике, и спеке. Исправить текст:
  «3 дня при route 1 дне и сроке 4 дня приходят в тик дедлайна → провал
  −0.20; штраф опоздания срабатывает на 1–2 днях задержки». Заодно
  отметить в trade.hpp:327-330, что max_late_reputation_penalty = 0.30
  (6 дней) в суточном темпе с max_delay_days = 3 недостижим (реальный
  потолок 0.15; кап бьёт только при пропущенных сутках/API, как в тесте
  very_late), либо пересмотреть пару констант решением.

[minor] tests/economy/trade/trade_perf.cpp:113-118 — в текущем дереве
  Debug-порог 0.3 мс/день (Release 0.2), а в evidence M46-ECON-01
  (M46-ECON-01.worktree.bench.log:23) бюджет был 0.20 мс/день; acceptance
  M47-ECON-TRADE-01 требует «<= 0.2 мс/день Debug». Shell недоступен,
  подтвердить, входило ли изменение 0.20→0.30 в этот дифф, не могу. Если
  входило — вернуть 0.2: фактический p95 0.059 проходит его с запасом
  >3×, ослабление теста ничем не оправдано (или приложить отдельный
  perf-лог/решение); если это другой коммит — зафиксировать в отчёте
  батча.

[minor] src/economy/trade/trade.cpp:705-723 — update_world_pos считает
  прогресс по eta_tick без stall_days. В день задержки (eta_tick <= now <
  eta_tick + stall_days*1200) караван ещё EnRoute и может быть ограблен
  (advance_day:876-880), но world_pos уже равен destination; если UI/лог
  когда-либо начнёт отрисовывать позицию каравана, игрок увидит караван на
  посту за сутки до Arrived. Использовать effective_eta = eta_tick +
  stall_days * kTradeTicksPerDay как знаменатель/границу.

[minor] tests/economy/trade/test_trade.cpp:746-797 — нет теста на
  max_delay_days == 0 (документированное отключение в trade.hpp:335:
  delay_caravan должен всегда возвращать false и не менять stall_days),
  на несуществующий id и на повторную задержку после провала контракта.
  Также нет проверки, что задержанный караван не занимает чужой слот
  прибытия (delay_caravan не вызывает reserve_arrival).

зона: ok — изменения в src/economy/** и tests/economy/**; контракт
  include/contracts/economy.hpp и схемы не менялись (по чтению/грепу;
  git diff недоступен). Процессный риск: зона задачи `src/economy/**`
  пересекается с M47-ECON-TRADE-01/M47-ECON-MARKET-01 при parallel_safe:
  true, а main_trade.yaml не зависит от M47-ECON-LATE и явно «без
  FactionSystem».
тесты: ok, с оговоркой — acceptance-тесты на месте и зелёные; не хватает
  max_delay_days=0/несуществующий id; trade_perf Debug-порог 0.3 вместо
  0.20 требует объяснения/возврата (p95 0.059 проходит 0.2).
риски: (а) зависимость от main: пока M47-MAIN-TRADE не вызовет
  delay_caravan в бурю/снег, штраф опоздания по-прежнему мёртв для
  игрока; (б) пересечение зон/дублирование acceptance `delay_caravan` в
  M47-ECON-TRADE-01 — при запуске этого таска поверх 587f3be возможен
  конфликт baseline/атрибуции, развести до батча; (в) FactionSystem не
  входит ни в M47-MAIN-TRADE, ни в D-014 — либо задача, либо явная
  запись в DECISIONS; (г) Config остаётся агрегатно инициализируемым,
  новые поля в конце Config (max_delay_days) безопасны для `Config{a,b}`,
  но при вставке полей в середину сломаются десятки вызовов.
```

## design

```text
[minor] Кап 0.30 (−0.30 реп.) и 6-дневный сценарий не встречаются в живой
  петле: max_delay_days = 3 даёт максимум −0.15, а при сроке оффера 4 дня и
  route 1–2 днях 3-й день задержки приходит в дедлайн и превращается в
  провал −0.20 без штрафа за опоздание. Это не ломает цикл (двойного
  штрафа нет), но одна из двух ручек штрафа фактически регулирует только
  тестовый API. Альтернатива: либо явно назвать cap защитой от
  пропущенных суток/модов в комментарии, либо свести штраф к «−0.05 за
  день задержки, максимум 3 дня = −0.15» и убрать 0.30 из дефолтов.

[minor] Игрок пока не видит ни опоздания, ни штрафа: delay_caravan не
  вызывается в main. Это принято acceptance #4 (интеграция — M47-MAIN-TRADE),
  но напоминание: до подключения бури в main и вывода строки опоздания в
  лог/статус эта работа — инфраструктура, а не «улучшение для игрока».

нужность: средняя — задача закрывает долг M46 (достижимое опоздание по
  D-014, численное обоснование, два недостающих теста), но ценность для
  игрока появится только после M47-MAIN-TRADE; сама по себе не создаёт
  новых механик.
игровой цикл: усиливает шаг «торгуй» (решение принять оффер перед
  бурей/снегом vs подождать) — но только после подключения main;
  «исследуй/добудь/построй/защити» не затронуты. До подключения main
  дублирования нет, потому что вклада в петлю нет.
баланс: штраф за опоздание теперь достижим и привязан к репутации
  фракции; двойной штраф с дедлайном снят тестом; 0.05/день соразмерен
  провалу 0.20 (четверть), но фактический потолок в суточном темпе 0.15
  при объявленном 0.30; охрана по-прежнему полностью обнуляет риск
  груза (из M46, не эта задача).
фан: новых решений в минуту у игрока пока ноль (API не вызывается из
  main); потенциал — тайминг отправки каравана в бурю/снег, когда
  M47-MAIN-TRADE подключит погоду и офферы.
упростить: убрать дублирующий cap 0.30 (или описать его как API-guard);
  в комментариях оставить одну арифметически верную таблицу «1–2 дня
  задержки → −0.05..−0.10, 3 дня → дедлайн-провал −0.20».
выбросить: ничего из диффа выбрасывать не нужно — это добивка ревью;
  откладывать интеграцию в main (M47-MAIN-TRADE) и FactionSystem
  (отдельное решение/задача) правильно, но FactionSystem нужно где-то
  зафиксировать, иначе acceptance #4 остаётся без адресата.
```

## verdict

`approve` — блокеров нет; minor'ы (неверный комментарий про «один день
запаса»/недостижимый cap 0.30, Debug-порог `trade_perf` 0.3 vs 0.20, тест
`max_delay_days = 0`) и процессные хвосты (пересечение зон с
M47-ECON-TRADE-01/M47-ECON-MARKET-01, `depends_on`/FactionSystem в
M47-MAIN-TRADE) закрыть отдельными правками/решением оркестратора.

## actions

1. Исправить `src/economy/trade/trade.hpp:327-337`: убрать «3 дня …
   оставляют один день запаса» (3 дня бури при route 1 дне и сроке 4 дня
   приходят ровно в дедлайн → `deadline_hit` → провал −0.20 без штрафа за
   опоздание, как и говорит спека §7.3) и явно отметить, что
   `max_late_reputation_penalty = 0.30` (6 дней) недостижим в суточном
   темпе при `max_delay_days = 3` (фактический потолок −0.15) — либо
   пересмотреть пару констант записью в DECISIONS.
2. Подтвердить или откатить `tests/economy/trade/trade_perf.cpp:113-118`:
   вернуть Debug-порог 0.20 мс/день (в M46-логе бюджет был 0.20,
   acceptance M47-ECON-TRADE-01 требует 0.2, фактический p95 0.059
   проходит с запасом), либо приложить отдельный perf-лог/решение; после
   финальной сборки переснять evidence как
   `tasks/evidence/M47-ECON-LATE.587f3be.{build,test,bench}.log` и
   добавить тест `delay_caravan_disabled_when_max_delay_zero`.
3. Оркестратору до следующего батча: развести пересекающиеся зоны
   `M47-ECON-LATE` (`src/economy/**`) с `M47-ECON-TRADE-01`/
   `M47-ECON-MARKET-01` (убрать дубль `delay_caravan`/кольца/спреда из их
   acceptance или выстроить `depends_on`), добавить `M47-ECON-LATE` в
   `depends_on` `M47-MAIN-TRADE` и либо завести отдельную задачу на
   `FactionSystem` в `src/main.cpp`, либо зафиксировать в
   `docs/design/DECISIONS.md`, что он вне M47 (сейчас в goal
   `M47-MAIN-TRADE` «без FactionSystem», а acceptance #4 говорит
   «FactionSystem к main»).

## evidence

- `tasks/evidence/M47-ECON-LATE.worktree.build.log` — rc 0, 21:46:27,
  `cmake --build build/tasks/M47-ECON-LATE --target economy economy_tests
  trade_perf -j 2`; пересобраны `factions.cpp`, `market.cpp`,
  `contract_system.cpp`, `trade.cpp`, все economy-тесты и `trade_perf`.
  Взят как есть, не перезапускал (shell недоступен).
- `tasks/evidence/M47-ECON-LATE.worktree.test.log` — rc 0, 21:47:38,
  `ctest -R 'economy|trade'`: 5/5 passed (`economy_factions`,
  `economy_market`, `economy_trade`, `trade`, `trade_perf`), 1.66 s; снят
  после сборки 21:46, не устаревший. Команда шире yaml (`-R economy`), что
  ок. Взят как есть.
- `tasks/evidence/M47-ECON-LATE.worktree.bench.log` — rc 0, 21:47:40,
  `trade_perf`: 1000 караванов / 200 дней p50 0.0560 ms, p95 0.0590 ms,
  max 0.0914 ms (Debug-бюджет 0.30 ms/day); граф 1000/32 p95 0.0545
  ms/day (бюджет 2.00); `ok`. Взят как есть; расхождение бюджета с
  0.20 из M46-лога отмечено в code/minor.
- `src/economy/trade/trade.cpp:432-444, 545-576, 753-819, 869-894` —
  реализация `delay_caravan`/`robbery_chance`/`begin_arrival`/`advance_day`,
  сверка с acceptance и тестами.
- `tests/economy/trade/test_trade.cpp:630-654, 701-844`,
  `tests/economy/market/test_market_analytics.cpp:173-236` — новые тесты
  клампа веса, достижимого опоздания, капа, NPC, двойного штрафа, кольца
  40 дней.
- `docs/design/DECISIONS.md:171-179` (D-014) — принятое решение по
  опозданию в бурю и scope.
- `tasks/M47/main_trade.yaml`, `tasks/M47/econ_trade.yaml`,
  `tasks/M47/econ_market.yaml`, `tasks/board.md:434` — follow-up и
  пересечение зон/acceptance; `src/main.cpp` grep — интеграции
  `MarketSystem`/`FactionSystem`/`delay_caravan` нет.
- `include/contracts/economy.hpp` grep — новых полей нет.
- `git diff --stat`/`git show` не запускались: shell в сессии запрещён;
  build/test/bench не перезапускал по той же причине и потому что
  evidence зелёный и снят после сборки.
