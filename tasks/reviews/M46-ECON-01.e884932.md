# Critic report — `M46-ECON-01`

- task: `M46-ECON-01`
- commit: `950533a..e884932` («M46-ECON-01: late penalty only player-linked,
  neutral faction no dole, trade tests»)
- zone: `src/economy/**`, `tests/economy/**`
- date: `2026-12-16`
- critic: `critic`

Повторное ревью после `needs work` (`tasks/reviews/M46-ECON-01.c32a157.md`).
Shell в этой сессии запрещён, поэтому `git show e884932` и `git diff --stat`
не запускались: проверял текущие файлы зоны (HEAD = потомок `e884932`, в
`src/economy/**`/`tests/economy/**` правок после него не видно), evidence-логи
и `git`-лог. Зона подтверждена чтением/грепом: `include/contracts/economy.hpp`
и `data/schema/**` новых полей (`late_reputation_weight`, `cargo_risk_weight`,
`volatility`) не содержат, новых зависимостей нет. Решение дизайнера —
`docs/design/DECISIONS.md` D-005 (строка 83).

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | `3–5 улучшений, обоснованы` | выполнено (с оговоркой) | Пять улучшений на месте: аналитика `moving_average`/`volatility` (`market.cpp:282-331`), волатильный спред (`market.cpp:333-340`), риск груза (`trade.cpp:518-549`), штраф за опоздание (`trade.cpp:726-785`), доход фракции от репутации (`factions.cpp:626-634`). Обоснование — комментарии в коде (формулы, потолки, «нейтраль = как до M46»); чисел `1.5` / `0.5` / `0.05` количественно не обосновано ни в коде, ни в приложенном к задаче отчёте (COMMIT_EDITMSG/дерево отчёта §10 не содержат) — см. code/minor. |
| 2 | `старые тесты + новые` | выполнено | Старые тесты не отключены и не ослаблены; новые на месте: `npc_late_caravan_keeps_reputation` (`test_trade.cpp:675-696`), `main daily tempo never marks caravans late` (`test_trade.cpp:698-718`), `neutral_faction_has_no_player_income` (`test_factions.cpp:363-405`), magnitude `friendly - neutral` 0.4..0.6 (`test_factions.cpp:357-360`). Evidence `M46-ECON-01.worktree.test.log`: rc 0, 3/3 (`economy_factions`, `economy_market`, `economy_trade`) passed. Оговорка: test-лог снят в 16:27, а build-лог в 16:41 пересобрал `test_trade.cpp.o`, `test_factions.cpp.o`, `trade_perf.cpp.o` — до закрытия обновить test-лог после финальной сборки (code/minor). |
| 3 | `бюджет не хуже` | выполнено | `M46-ECON-01.worktree.bench.log`: rc 0, `trade_perf` — 1000 караванов/200 дней p50 0.0848 ms, p95 0.1312 ms (бюджет 0.20 ms/day), граф-сцена 1000/32 p95 0.0605 ms/day (бюджет 2.00), `ok`. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | Обе правки прошлого ревью корректны: `player_caravan` проверяет `linked != nullptr && linked->faction == caravan.faction` (`trade.cpp:752-756`), штраф один раз в `begin_arrival`, кап `max_late_reputation_penalty`; вклад игрока — `kPlayerTradeWealth * max(0, player_trade_factor - kTradeNeutralBase)` (`factions.cpp:631-634`), нейтраль 0 (побитово как до M46), вражда/война 0, комментарий про «прежнее значение» исправлен. Минусы: прокси «караван игрока = контракт той же фракции» не проверяет `contract->linked_caravan == caravan.id` и в будущем накажет NPC-караван с контрактом своей фракции; штраф за опоздание может сложиться со штрафом провала по дедлайну контракта (`fail_contract`), теста на это нет. |
| tests | 4 | Границы хорошие: NPC без контракта, чужой контракт, кап 0.30, `late_reputation_penalty = 0`, нейтраль/вражда/дружественная magnitude, темп main (6 дней, `late_days == 0`). Нет: клампа `cargo_risk_weight` сверху (`> kMaxCargoRiskWeight`), переполнения кольца истории (`kHistoryDays = 30`, пишется 12 дней), теста на двойной штраф дедлайн+опоздание. Test-лог устарел относительно последней сборки тестовых TU (timestamp). |
| zone | 5 | Код и тесты только в `src/economy/**` + `tests/economy/**`; `include/contracts/economy.hpp`, `data/schema/**` не тронуты; `docs/design/DECISIONS.md` — зона designer, evidence — исполнителя. |
| need | 3 | Как заготовка модуля — осмысленно и аккуратно; для игрока сейчас ноль из пяти каналов: `MarketSystem`/`FactionSystem` по-прежнему не упомянуты в `src/main.cpp`, `add_cargo`/`set_guard` никто вне тестов не зовёт. |
| loop/balance | 3 | Безусловная дотация убрана (нейтраль вернулась к дополнению M46, союзный канал — до +0.875/день против +0.5 до M46, величина не покрыта magnitude-тестом); штраф опоздания в живом темпе не срабатывает (тест сам это фиксирует) — по-прежнему мёртвая механика; охрана по-прежнему полностью обнуляет риск груза. |
| ux/clarity | 3 | Документация честная и подробная, включая прямое «в суточном темпе main late_days == 0, штраф не срабатывает» (`trade.cpp:749-751`, `trade.hpp:26-27`); но три ручки на один предел спреда остались (`kMaxVolatility`/`kVolatilitySpreadGain`/`kMaxSpreadFactor`), `moving_average()` без потребителя, численного обоснования констант нет. |

## code

```text
[major] src/economy/trade/trade.cpp:752-756 — «караван игрока» определяется
  как любой караван с linked_contract, чей контракт той же фракции. Сценарий:
  когда NPC-караванам начнут вешать контракты своей фракции (эскорт/доставка
  NPC), их опоздание снова будет молча ронять репутацию игрока; `link_contract`
  не запрещает перепривязку (caravan1.linked_contract остаётся указывать на
  контракт, чей linked_caravan уже caravan2). Проверять
  `linked->linked_caravan == caravan.id` и завести явный признак владельца
  (или флаг контракта) до подключения трейда к main; в комментарии честно
  назвать прокси. Сейчас в main караваны без контрактов, так что это риск
  следующего шага, не текущая поломка.

[major] tasks/evidence/M46-ECON-01.worktree.test.log — лог снят в 16:27:15,
  а build-лог в 16:41:42 пересобрал ровно test_trade.cpp, test_factions.cpp и
  trade_perf.cpp. Значит зелёный прогон не привязан к финальным тестовым TU,
  которые несут новые кейсы (npc_late_caravan_keeps_reputation, main tempo,
  neutral_faction_has_no_player_income). Перепрогнать
  `ctest --test-dir build/tasks/M46-ECON-01 -R economy --output-on-failure`
  после сборки 16:41 и заменить test-лог (rc + хвост) на
  `tasks/evidence/M46-ECON-01.e884932.test.log`.

[minor] src/economy/trade/trade.cpp:757-766 vs 850-857 — если у каравана
  игрока одновременно прошёл дедлайн контракта и он опоздал, `fail_contract`
  спишет `penalty_reputation` по дедлайну, а `begin_arrival` затем ещё
  `late_days * 0.05`: репутация падает дважды за одно событие. Теста нет.
  Либо осознанно задокументировать/покрыть тестом, либо не штрафовать
  повторно, если контракт уже failed.

[minor] src/economy/market/market.hpp:188-192, src/economy/trade/trade.hpp:302-313,
  src/economy/factions/factions.hpp:180-184 — числа 1.5 / 0.5 / 0.05 не
  обоснованы количественно, только описаны. Три ручки спреда по-прежнему
  дублируют один предел: `kVolatilitySpreadGain = 1.5` * `vol = 0.667` уже
  упирается в `kMaxSpreadFactor = 2.0`, выше `kMaxVolatility = 2.0` не видно.
  Свести к двум осмысленным (gain + cap) и в комментарии указать, при какой
  волатильности наступает потолок.

[minor] tests/economy/trade/test_trade.cpp:582-628 — нет теста клампа
  `cargo_risk_weight` сверху (`> kMaxCargoRiskWeight`, ожидается множитель
  2.0); есть только 0.0 и -3.0.

[minor] tests/economy/market/test_market_analytics.cpp:47-96 — кольцо истории
  не проверено на переполнении: пишется 12 дней при `kHistoryDays = 30`,
  значит ring_slot/head для новых функций не тестируется. Добавить 40 дней с
  известным рядом и ожиданием среднего/vol по последним 14.

[minor] docs/SPEC.md:554 — история/волатильность как фактор цены в SPEC не
  отражены; docs/** — зона интегратора, нужен doc-request.

зона: ok — src/economy/** + tests/economy/**; контракт и схемы не тронуты,
  новых зависимостей нет.
тесты: ok, с оговоркой — см. stale test-лог и пробелы (кламп веса сверху,
  кольцо истории, двойной штраф).
риски: (а) `robbery_chance` теперь на каждый караван в сутки обходит
  `cargo_units` по всем стекам; перф-сцена кладёт 1 стек на караван — при
  многих мелких стеках (до capacity стеков) стоимость вырастет незаметно для
  бюджета, стоит кэшировать units или добавить сцену со стеками; (б)
  `PlayerStanding/wealth` входят в `digest()`/хеш налётов, значит любая
  правка `kPlayerTradeWealth` снова сдвинет исходы налётов — это надо
  держать явным balance-решением; (в) Config остаётся агрегатно
  инициализируемым (`Config{a,b}`), при вставке новых полей в середину
  десятки вызовов молча поменяют смысл.
```

## design

```text
[major] Штраф за опоздание по-прежнему не может сработать в живой петле:
  новый тест `main daily tempo never marks caravans late` сам это доказывает
  (`late_days == 0` при суточном `advance_day`, `route.days` 1/2 кратны
  суткам). Предыдущее ревью и D-005 требовали либо сделать опоздание
  достижимым (событие/перемаршрут, сдвигающий now относительно eta), либо
  убрать штраф из коммита до такого события. В итоге оставлены поля
  Config, ветка в `begin_arrival`, событие `Delayed` и тесты, которые для
  игрока ничего не делают — только честный комментарий «не срабатывает».
  Это не блокер (поведение в темпе main не изменилось, код opt-in и
  задокументирован), но долг: закрыть отдельной задачей/решением — либо
  вернуть штраф вместе с ETA-сдвигающим событием, либо удалить его из
  M46 и не тащить до подключения трейда.

[major] Игрок по-прежнему не чувствует ни одного из пяти улучшений:
  `MarketSystem`/`FactionSystem` не упомянуты в `src/main.cpp` (grep — 0
  совпадений), `add_cargo`/`set_guard` не зовёт никто вне тестов, поэтому
  `cargo_factor = 1.0` и волатильный спред виден только тестам. Фича как
  заготовка модуля корректна, но если её выбросить сегодня — игра для
  игрока не изменится. Альтернатива на 80% ценности: следующей задачей
  подключить `MarketSystem`/`FactionSystem` к main и вывести спред в данные
  котировки (иначе игрок прочитает расширенный спред как баг), а до этого
  не считать эти каналы «улучшениями для игрока».

[minor] Баланс риска груза: полный трюм поднимает шанс ограбления до 2×,
  но полный комплект охраны (`guard >= guard_required`) по-прежнему обнуляет
  риск целиком — «одна кнопка» решает всё, а гружёный караван без охраны
  строго хуже прежнего без компенсации в цене доставки. При подключении
  трейда либо сделать охрану платной/занимающей время, либо дать убывающую
  отдачу, а не полный ноль для любого guard >= required.

[minor] Союзный канал дохода фракции от игрока вырос относительно M46-базы
  до +0.875/день (factor до 1.375, excess 0.875) против +0.5 до M46;
  magnitude-тест проверяет только дружественную репутацию 100 (+0.5) и не
  фиксирует союзный потолок. Либо добавить тест, либо принять записью
  балансного решения.

нужность: средняя (как инфраструктура модуля; для игрока в живой петле
  сейчас низкая — 0 из 5 каналов подключены).
игровой цикл: волатильный спред усиливает шаг «продай» (выбор момента против
  паники после шока), риск груза — шаг «защити» (охрана/загрузка), но оба
  не соединены с UI/main; «исследуй» и «построй» не затронуты. Доход фракции
  от репутации дублирует уже существующие каналы репутации в дипломатию.
баланс: убрана безусловная дотация нейтралям — это главная правка ревью,
  сделано верно (нейтраль 0, вражда 0, тест побитово). Остаются: союз до
  1.75× старого союза без magnitude-теста, охрана полностью обнуляет риск
  груза, спящий штраф репутации.
фан: новых решений в минуту у игрока пока ноль: он не грузит трюм, не
  нанимает охрану и не может опоздать. Потенциал есть у спреда (тайминг) и
  груза (охрана/цена), когда их подключат.
упростить: свернуть три предела спреда в два (gain + cap); `moving_average`
  убрать до появления потребителя (UI-котировка «средняя за 14 дней»).
выбросить: штраф репутации за опоздание из этого коммита до события,
  сдвигающего ETA/пропускающего сутки; либо явно принять его как opt-in-API
  решением decision-critic.
```

## verdict

`approve` — блокеров нет; [major] по спящему штрафу опоздания и по
неподключённым каналам закрыть отдельной задачей или решением
decision-critic, test-лог обновить после финальной сборки.

## actions

1. Перепрогнать `ctest --test-dir build/tasks/M46-ECON-01 -R economy
   --output-on-failure` на сборке 16:41 и заменить
   `tasks/evidence/M46-ECON-01.worktree.test.log` на
   `tasks/evidence/M46-ECON-01.e884932.test.log` (rc + хвост 3/3), чтобы
   evidence подтверждал именно финальные `test_trade.cpp`/`test_factions.cpp`.
2. Дописать в `market.hpp:190`, `trade.hpp:302-313`, `factions.hpp:180-184`
   численное обоснование констант (`cargo_risk_weight = 0.5` → полный трюм
   +50% риска при потолке 2×; `late_reputation_penalty = 0.05`,
   `max_late_reputation_penalty = 0.30` ≈ 6 дней до капа;
   `kVolatilitySpreadGain = 1.5` → потолок `kMaxSpreadFactor = 2.0`
   достигается около `vol = 0.667`, `kMaxVolatility` — только защита от
   деления) и добавить тесты `cargo_risk_weight_cap_above_one` (> 1.0 →
   множитель ровно 2.0) и `history_ring_wraps_40_days` (среднее/vol по 14
   последним при 40 записанных днях).
3. Решением decision-critic/отдельной задачей закрыть design-major:
   штраф репутации за опоздание либо убрать из M46 до появления события,
   сдвигающего ETA/пропускающего сутки, либо зафиксировать как осознанный
   opt-in API; в следующей задаче подключить `MarketSystem`/`FactionSystem`
   к `main` и отдать спред в данные котировки, чтобы механика была видна
   игроку.

## evidence

- `tasks/evidence/M46-ECON-01.worktree.build.log` — rc 0, команда
  `cmake --build build/tasks/M46-ECON-01 --target economy economy_tests
  trade_perf -j 2`, 16:41:42; пересобраны `test_trade.cpp.o`,
  `test_factions.cpp.o`, `trade_perf.cpp.o` (отсюда вывод об устаревшем
  test-логе).
- `tasks/evidence/M46-ECON-01.worktree.test.log` — rc 0, `ctest -R economy`,
  16:27:15, 3/3 passed (`economy_factions`, `economy_market`,
  `economy_trade`), 1.53 s; взят как зелёный прогон, но помечен как
  устаревший относительно сборки 16:41.
- `tasks/evidence/M46-ECON-01.worktree.bench.log` — rc 0, 16:41:44,
  `trade_perf` (ctest #24): p50 0.0848 / p95 0.1312 ms при бюджете 0.20
  ms/day; граф-сцена 1000 караванов / 32 поста p95 0.0605 ms/day при
  бюджете 2.00; `trade_perf: ok`.
- `src/economy/trade/trade.cpp:726-785` — штраф только при
  `linked_contract != 0 && linked->faction == caravan.faction`, кап
  `max_late_reputation_penalty`, комментарий про `late_days == 0` в темпе
  main.
- `src/economy/factions/factions.cpp:626-634` — вклад игрока
  `kPlayerTradeWealth * max(0, player_trade_factor - kTradeNeutralBase)`,
  нейтраль 0; `include/contracts/economy.hpp` новых полей не содержит.
- `tests/economy/trade/test_trade.cpp:675-718` — `npc_late_caravan_keeps_reputation`
  (NPC без контракта и чужой контракт) и `main daily tempo never marks
  caravans late` (Pack route.days=1, Freight 2, 6 суток → `late_days == 0`,
  репутация 0); `tests/economy/factions/test_factions.cpp:363-405` —
  `neutral_faction_has_no_player_income` (побитовое совпадение с формулой
  без вклада игрока) и magnitude 0.4..0.6 на `:357-360`.
- `src/main.cpp:3196-3230`, `:3897-3914` — `spawn_caravan` Pack/Freight с
  `route.days` 1/2 и `advance_day` ровно раз в сутки; grep по `src/main.cpp`
  не находит `MarketSystem`/`FactionSystem`, `add_cargo`/`set_guard` вне
  тестов не вызываются.
- `docs/design/DECISIONS.md:83` (D-005) — принятое решение по экономике
  (штраф только каравану игрока; нейтраль 0).
- Заново **не** запускал build/test/bench: shell в сессии запрещён, а
  build/bench-логи зелёные; замечание к test-логу — по timestamp, не по
  перепрогону.
