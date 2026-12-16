# Critic report — `M47-ECON-MARKET-01`

- task: `M47-ECON-MARKET-01`
- commit: `009d431` (`git show --stat 009d431`: 5 файлов, +187/−7)
- zone: `["src/economy/market/**", "tests/economy/market/**"]`
- date: `2026-12-16`
- critic: `critic`

Дифф проверен: `src/economy/market/market.cpp` (+9/−4),
`src/economy/market/market.hpp` (+8/−2),
`tests/economy/market/test_market_analytics.cpp` (+137/−1), плюс два
evidence-лога в `tasks/evidence/`. Это задача-добивка по ревью M46 (`M46-ECON-01`):
поведение `half_spread` переписано с `min(1 + gain*vol, cap)` на явное
сравнение с порогом (математически эквивалентно), добавлены `static_assert`
на константы спреда, комментарии про `kMaxVolatility` и два новых теста
(насыщение спреда, `kMaxVolatility` как clamp). `include/contracts/economy.hpp`
и схемы не тронуты (grep — только комментарий про `Market`).

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | half_spread: при vol >= (cap−1)/gain множитель ровно `kMaxSpreadFactor`; при vol=0 — 1.0; ask >= bid при любой репутации [−1,1] | выполнено | `market.cpp:333-345`: явное `vol >= (kMaxSpreadFactor-1)/kVolatilitySpreadGain` → `kHalfSpread * kMaxSpreadFactor`; ниже — `*(1+gain*vol)`. Тест `test_market_analytics.cpp:271-327`: пустая история → множитель 1.0 (плюс существующий `flat prices have zero volatility:136`), чередование 1.5/8.0 (CV≈0.684 > порога 0.667) → множитель ≈2.0, ask>=bid на шаге 0.25 в [−1,1] и на краях. Нет проверки ровно на границе vol == 0.6667 — см. code/minor. |
| 2 | `kMaxVolatility` задокументирован как потолок возврата `volatility()`, не второй предел спреда; комментарий и тест фиксируют | выполнено | `market.hpp:200-207` (дважды подряд — см. code/minor), `market.cpp:334-338`. Тест `test_market_analytics.cpp:329-370`: 13 дней 1.5 + день-шок (фактически 30 из-за `kPressureMax`, CV≈2.076 > 2.0) → `volatility() == kMaxVolatility`, но `spread_multiplier == kMaxSpreadFactor` (а не шире), ask>=bid. |
| 3 | 40 дней кольца с известным рядом: `moving_average`/`volatility` по последним `min(days, kHistoryDays)` (14 и 30) | выполнено | `test_market_analytics.cpp:195-269`: 40 дней, `history[0]==series[39]`, `history[29]==series[10]`, ручные mean/CV по дням 26..39 (окно 14) и 10..39 (окно 30), оба `< kMaxVolatility`; сам тест переполнения существовал с `587f3be`, здесь дописана проверка `volatility(..., kHistoryDays)` и ручной CV30. |
| 4 | market tests и перф 10k без ослабления бюджета | выполнено (с оговоркой) | Дифф 009d431 бюджеты не менял (`test_market_history.cpp:247-255`: 2 мс Debug, 0.5 Release, 20 под санитайзерами остались прежними; `test_market_elasticity.cpp:283-291` — 4 мс Debug, но это `0eeacdb`/D-023, не этот коммит). Evidence `worktree.test.log`: rc 0, `economy_market` passed 0.05 s. Оговорка: ctest без `-V` не печатает `printf` перф-теста, поэтому число 0.1878 ms/day из отчёта из лога не проверяется — см. code/minor. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 5 | Изменение `half_spread` эквивалентно старому `min`, граница обработана явно; `static_assert(kVolatilitySpreadGain > 0)` и `kMaxSpreadFactor >= 1` добавлены; `kHalfSpread*kMaxSpreadFactor < 1` по-прежнему держит bid > 0; комментарии соответствуют коду. Придирка одна: нет `static_assert` на связь «порог насыщения ≤ kMaxVolatility». |
| tests | 4 | Покрыты оба acceptance-теста и 30-дневное окно кольца; границы репутации и пустая история есть. Минусы: экстремальный тест использует заведомо недостижимую цену 59 (клампится в 30, запас CV до 2.0 всего ~3.8%) и helper `push_close` молча врёт про «desired price» при `desired/base > kPressureMax`; нет проверки ровно на пороге vol. |
| zone | 5 | Все правки в `src/economy/market/**`, `tests/economy/market/**` и `tasks/evidence/**`; контракт и схемы не тронуты. |
| need | 3 | Закрывает долг ревью M46 (три ручки на один предел, отсутствие тестов кольца/насыщения); новых механик и изменений для игрока нет — ценность проявится только после `M47-MAIN-TRADE`. |
| loop/balance | 3 | Балансово нейтрально: единственный предел спреда 2× (полуспред ≤0.12, bid>0) при vol≈0.667; `kMaxVolatility=2.0` спред не расширяет. В живой петле пока не работает — `src/main.cpp` `MarketSystem` не создаёт (grep 0), это follow-up `M47-MAIN-TRADE`. |
| ux/clarity | 4 | Комментарии точные и с числами; дублирование абзаца про `kMaxVolatility` (`market.hpp:200-203` и `:205-207`) и evidence с именем `.worktree` при существующем sha — мелкие шероховатости. |

## code

```text
[minor] src/economy/market/market.hpp:212-213 — static_assert проверяет
  только gain > 0 и cap >= 1, но не связывает достижимость
  kMaxSpreadFactor с kMaxVolatility. При будущем тюнинге
  kVolatilitySpreadGain < (kMaxSpreadFactor-1)/kMaxVolatility (например
  gain 0.2) порог насыщения станет > 2.0, volatility() заклампится раньше,
  и kMaxVolatility де-факто снова станет вторым пределом спреда — ровно то,
  что эта задача запрещает комментарием. Добавить:
  static_assert((kMaxSpreadFactor - 1.0f) / kVolatilitySpreadGain <= kMaxVolatility,
                "spread cap must be reachable before volatility clamp");
  (при текущих 1.5/2.0/2.0: 0.667 <= 2.0 — проходит).

[minor] tests/economy/market/test_market_analytics.cpp:342-345 — в
  extreme-тесте push_close(..., 59.0) не даёт цену 59: pressure=59/3≈19.7
  клампится kPressureMax=10 → цена закрытия 30.0. Тест считает CV по
  фактической истории (30), получает ≈2.076 > 2.0 и проходит, но запас до
  потолка всего 3.8% — при смене kPressureMax/базы/сглаживания тест сломается
  не по делу, а комментарий «последний день — шок» на 59 вводит в
  заблуждение; helper push_close (строки 55-66) тоже обещает «ровно
  заданную цену» без оговорки о клампах pressure/min/max. Исправить:
  передавать достижимое значение (например 29.5) или считать ожидаемое
  через kPressureMax и явно требовать cv > kMaxVolatility с запасом.

[minor] tests/economy/market/test_market_analytics.cpp:271-327 — проверяется
  насыщение при CV≈0.684 (выше порога), но не на самой границе
  vol == (kMaxSpreadFactor-1)/kVolatilitySpreadGain, поэтому правило
  `>=` не закреплено (строгое `>` дало бы тот же результат в пределах
  допуска 1e-4). Если хочется зафиксировать именно границу — собрать ряд с
  CV чуть ниже (например 0.64) и проверить ожидаемый множитель
  1+gain*cv, плюс ряд с CV чуть выше 0.667 → ровно 2.0.

[minor] src/economy/market/market.hpp:200-207 — один и тот же тезис про
  kMaxVolatility («только потолок возврата, не второй предел спреда»)
  продублирован в блоке численного обоснования и в комментарии к константе.
  Оставить один (лучше у константы, а в блоке — только числа).

[minor] tasks/evidence/M47-ECON-MARKET-01.worktree.{build,test}.log —
  имя `.worktree`, хотя задача закоммичена как `009d431` (тот же замечание
  было у M47-ECON-LATE). Плюс `ctest` без `-V` не выводит printf перф-теста,
  поэтому заявленные 0.1878 ms/day (10k товаров) из evidence не
  подтверждаются — rc 0 доказывает только «< 2 мс Debug». Переснять с -V
  или приложить отдельный perf-лог.

зона: ok — market.cpp, market.hpp, test_market_analytics.cpp, evidence;
  include/contracts/economy.hpp и схемы не менялись.
тесты: ok — acceptance #1–#3 покрыты; не хватает граничного vol на пороге и
  явной проверки «vol=0 через плоскую историю» (есть только пустая история
  + плоская в другом тесте, что приемлемо).
риски: (а) при тюнинге констант без предложенного static_assert
  kMaxVolatility снова может стать реальным пределом спреда; (б) тест
  extreme хрупок из-за недостижимой цены 59; (в) без main.cpp 4 товара /
  сезон / шум 0.05 в игре не работают — это M47-MAIN-TRADE
  (`tasks/M47/main_trade.yaml`, depends_on содержит M47-ECON-MARKET-01,
  zone src/main.cpp, acceptance покрывает 4 товара/сезон/шум) — follow-up
  корректно заведён и вне зоны этой задачи; (г) evidence назван worktree.
```

## design

```text
[minor] Игрок в этой задаче не видит ничего: src/main.cpp не создаёт
  MarketSystem (grep по main.cpp — 0), цены/спред в офферах появятся только
  в M47-MAIN-TRADE. Ценность текущего коммита — снять ловушку «три ручки на
  один предел» до того, как код начнут тюнить под живую экономику, и
  закрепить тестом поведение кольца на 40 днях и насыщение спреда.
  Альтернатива «оставить как было» отклонена обоснованно: ревью M46
  показало, что kMaxVolatility=2.0 декоративен, и без теста будущая правка
  констант могла молча изменить баланс.

нужность: средняя — инфраструктурная добивка долга ревью M46; сама по себе
  новых решений игроку не даёт, но дешёво страхует баланс спреда перед
  подключением в main.
игровой цикл: шаг «торговля» (SPEC §1.7) усилится, когда спред/волатильность
  начнут входить в награду оффера (M47-MAIN-TRADE); сейчас вклад в петлю 0,
  дублирования нет.
баланс: один предел — множитель полуспреда ≤2× (полуспред ≤0.12,
  bid остаётся >0 за счёт static_assert); насыщение при CV≈0.667 означает,
  что резкие шоки не раздувают спред бесконечно; kMaxVolatility=2.0 —
  только отображение, это теперь верно и закреплено тестом. «Одной кнопки»
  в этой задаче нет.
фан: новых решений/действий игрока нет; эффект — честные цены в панели T
  после интеграции (резкий рынок → дороже купить/дешевле продать).
упростить: убрать дублирующий комментарий про kMaxVolatility в market.hpp;
  в тестах заменить магическое 59 на достижимую цену/расчёт от kPressureMax.
выбросить: ничего из диффа — это мелкая добивка; интеграцию в main
  (4 товара/сезон/шум) правильно оставить в M47-MAIN-TRADE, а не тащить в
  эту зону.
```

## verdict

`approve` — блокеров нет; minor'ы (static_assert достижимости cap до clamp, хрупкое 59 в extreme-тесте, отсутствие проверки на самой границе порога, дубль комментария, evidence `.worktree` без `-V`) закрываются отдельными мелкими правками или follow-up.

## actions

1. Добавить в `src/economy/market/market.hpp` после существующих `static_assert`
   проверку достижимости потолка до клампа:
   `static_assert((kMaxSpreadFactor - 1.0f) / kVolatilitySpreadGain <= kMaxVolatility, ...)`,
   и удалить дублирующий абзац про `kMaxVolatility` (строки 200-203 или 205-207).
2. Исправить `tests/economy/market/test_market_analytics.cpp:340-346`: заменить
   недостижимую цену `59.0` на достижимую (или посчитать ожидаемый потолок
   через `kPressureMax`) и добавить ряд с CV чуть ниже/выше порога
   `0.6667`, чтобы закрепить правило `vol >= (kMaxSpreadFactor-1)/gain`.
3. Переснять evidence с `ctest -V` (чтобы в логе были видны `ms/day` для
   10k товаров и 1000×100) и назвать логи `M47-ECON-MARKET-01.009d431.{build,test}.log`;
   оркестратору — записать `critic.verdict: approve` и evidence в
   `tasks/M47/econ_market.yaml`, а `M47-MAIN-TRADE` (4 товара/сезон/шум 0.05
   в `src/main.cpp`) держать в очереди как уже заведённый зависит follow-up.

## evidence

- `tasks/evidence/M47-ECON-MARKET-01.worktree.build.log` — rc 0, 2026-12-16
  22:17:16, `cmake --build build/tasks/M47-ECON-MARKET-01 --target economy
  economy_market economy_market_tests -j 2`, хвост — линковка `economy`.
  Снят после правок (совпадает со временем коммита 22:17:24), взят как есть.
- `tasks/evidence/M47-ECON-MARKET-01.worktree.test.log` — rc 0, 22:17:18,
  `ctest --test-dir build/tasks/M47-ECON-MARKET-01 -R 'economy_market'`:
  1/1 passed (0.05 s, label `unit;economy`). Взят как есть; printf перф-теста
  в лог не попал (нет `-V`).
- `git show --stat 009d431` — 5 файлов: `src/economy/market/market.cpp` (+9/−4),
  `market.hpp` (+8/−2), `tests/economy/market/test_market_analytics.cpp`
  (+137/−1), два evidence-лога; бюджетных правок и изменений контракта нет.
- `src/economy/market/market.cpp:333-345`, `market.hpp:183-215, 382-405` —
  реализация/документация `half_spread`, `volatility`, `static_assert`.
- `tests/economy/market/test_market_analytics.cpp:195-370` — тесты кольца
  40 дней, насыщения спреда и `kMaxVolatility`-clamp.
- `tests/economy/market/test_market_history.cpp:219-255`,
  `test_market_elasticity.cpp:260-292` — бюджеты перф-тестов (2 и 4 мс Debug;
  ослабление 2→4 мс в `market_elasticity` — из `0eeacdb`/D-023, не 009d431).
- `docs/design/m47-trade-market.md` §4 (строки 73-74), §7.2 (271-276),
  `docs/design/DECISIONS.md` D-014 (171-179), D-023 (264-272).
- `src/main.cpp` grep `market|Market|set_daily_noise` — `MarketSystem` не
  подключён (0 совпадений), интеграция 4 товаров/сезона/шума — follow-up
  `tasks/M47/main_trade.yaml` (`depends_on: [M47-ECON-TRADE-01,
  M47-ECON-MARKET-01]`, `parallel_safe: false`, zone `src/main.cpp`).
- Тесты/сборку заново не перезапускал: evidence зелёный, снят после сборки,
  соответствует диффу.
