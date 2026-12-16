# Critic report — `M47-MAIN-BALANCE`

- task: `M47-MAIN-BALANCE`
- commit: `6054427..482db48` (`482db48e90b3872f63fa2798fff069be06c1be4f`; баланс-фикс
  `tile_is_pasture`/probe/zone лежит в `482db48` вместе с `M47-MAIN-FIRE` —
  см. `evidence`; `a16a8e4` после него — только `tasks/reviews/**` и
  `ui_work_status.yaml`, баланс-код не трогает)
- zone: `["src/main.cpp", "scripts/probe_m47_balance.gd"]` (зона задачи
  расширена в `tasks/M47/main_balance.yaml` тем же коммитом)
- date: `2026-12-17`
- critic: `critic`

Проверка: `git show --stat 482db48` — `scripts/probe_m47_balance.gd`,
`src/main.cpp` (вместе с M47-MAIN-FIRE), `tasks/M47/main_balance.yaml`,
четыре evidence-лога `M47-MAIN-BALANCE.worktree.{build,test,bench,nofarms}.log`;
`a16a8e4` — только reviews/tasks. По балансу сверены: удаление
`tile_is_pasture`, переход `tick_tamed_animals` на
`graze_all(kAnimalGrazePasture01)`, `samples <= kMigrationEmaWarmupDays`,
`zone` yaml, новая проба 59/59 и summary day 3/20/40, build `rc: 0`
(00:39:19) и test `85/85 rc 0` (00:40:06). Прочитаны
`scripts/probe_m47_balance.gd`, `tasks/M47/balance_tune.yaml`,
`tasks/M47/main_balance.yaml`, DECISIONS/D-024, спека §2.1/§2.2/§7/§8.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | §7 строки 8–9: seed 20261213, 59 грядок Grain, 40 суток (48000 тиков): pop на 3-и сутки == 20 (EMA warmup), на 20-е в [30,64], на 40-е в [44,64]; starving == 0 на 20-е и 40-е сутки; sc_deaths == 0; sc_food <= 2000; sc_water <= 3000; без грядок за 40 суток sc_food не растёт выше старта 600, starving > 0 хотя бы на одних сутках после 20-х, pop <= 20 | не выполнено (делегировано `M47-BALANCE-TUNE`/D-025) | Проба теперь честная: `final placed=59 requested=59 farms=59`, summary day 3/20/40 в логе. Факт: farms=59 → day3 `pop=19, deaths=1, gate=warmup`; day20 `pop=22, deaths=6, starving=0, food=710`; day40 `pop=34, deaths=16, starving=0, food=865, sc_water=3000`; farms=0 → day3 `pop=19, food=746, starving=0`; day20 `pop=16, food=546, deaths=6`; day40 `pop=9, food=413, starving=0, deaths=16`. Целевые числа acceptance не достигаются: day3 pop 19 (нужно 20), day20 22 (нужно 30–64), day40 34 (нужно 44–64), `sc_deaths=16` (нужно 0); без грядок `starving=0` после 20-х и `sc_food` доходил до 746 > 600 к 3-м суткам (вклад внешних поставок/караванов и неполного расхода). Это расхождение целевых оценок §2.2 с фактической симуляцией (смерти 16 одинаковы в обоих сценариях при `starving=0`, т.е. не от голода/грядок; причина требует разбора designer), а не регрессия кода этого фикса; заведена draft-задача `M47-BALANCE-TUNE` (designer, D-025) с `caused_by: M47-MAIN-BALANCE`. До её закрытия acceptance 8–9 остаётся открытым. |
| 2 | §7 строки 10–13: волна раз в 1200 тиков 2–4 жителя, при food < 2·future_pop или water < 1·future_pop или числе отсчётов EMA < 3 отклоняется и pop не меняется, причина отказа видна в логе; sc_food_prod_ema = 12 + floor(harvest_ema) + floor(animal_food_ema); spoil_per_day = fresh/14 + stored/180 (дробный); sc_food_need = ceil(future_pop*1) + herd_feed_units + culture_upkeep_units() + ceil(spoil_per_day), значения в get_status совпадают ±1; sc_food == fresh+stored <= 2000, sc_water <= 3000, переполнение растёт в sc_food_wasted/sc_water_wasted и не входит в sc_food_produced/sc_water_produced; порча ведер fresh (1/14) и stored (1/180) по D-019 копит double-остаток, видимые порции = ceil, fresh=100/stored=900 за сутки дают 7+5=12 и sc_food_spoiled += 12, fresh=10 за 14 вызовов теряет все 10, порча до нового прихода суток, после load остаток сброшен (расхождение <=1 порции) | частично | Warmup off-by-one исправлен и виден в пробе: day3 `gate=warmup` (`samples <= kMigrationEmaWarmupDays`, `src/main.cpp:5817-5820`), гейт открывается с 4-х суток. Формулы/ключи статуса согласованы: day40 `sc_food_need=48`, `sc_food_prod_ema=28`, `sc_spoil_per_day=4.8056`, `sc_food=865=fresh 0+stored 865`, `sc_food_need=1*?+herd 3+culture 6+ceil(spoil 4.81)=48` (для pop 34: 34+3+6+5=48 — совпадает), `sc_food <= 2000`, `sc_water <= 3000`, причины `gate: food`. Но поведенческих тестов (fresh=100/stored=900 → 12, fresh=10/14 суток, wave 2–4, warmup 3 волны, переполнение) в коммите нет — только печать пробы; probe всегда `rc 0`, даже когда значения не проходят acceptance. |
| 3 | §7 строки 14–16: культура — upkeep платится только из излишка над 2·living и только едой (stock=45, living=20, upkeep=6 -> списано 5, закрыта таверна, stock=40, камень не изменился; при stock=60 на следующих сутках таверна открывается, если surplus_after >= 2*3; порядок закрытия таверна→храм→искусство, открытие искусство→храм→таверна по D-013); труд — 59 грядок -> sc_farmers_needed=10, 4 головы -> sc_herders_needed=1, pop=20 (pool 15) -> farmers=10/herders=1/covered=8>=4; 90 грядок -> farmers=15/herders=0, скот не пасётся, sc_herd_feed_per_day == ceil(4*0.5 + 2*0.5) == 3; корм/продукт: 1 корм=1 еда, 1 молоко/яйцо=1 еда, за 10 суток на 4 покрытых головы разница (sc_milk+sc_eggs)-скот-корм в пределах ±1 на голову; недокормленные health01<=0 удаляются из стада | частично | Выпас отвязан от тайла: `tile_is_pasture` удалена (`src/main.cpp`), `tick_tamed_animals` делает `sc_grazed_ += tamed_animals_.graze_all(kAnimalGrazePasture01)`, `coverage()` вызывается в `update_labor` ежедневно/после load; непокрытый скот и не-скот `graze_all` отзывает. В пробе: `sc_farms=59`, `sc_farmers_needed=10`, `sc_herders_needed=2..3`, `sc_herd_covered=16..18`, `sc_herd_feed_per_day=3..4`, `sc_culture_active=3`, `sc_culture_upkeep=240` за 40 суток (6/сутки). Код культуры/труда/корма соответствует D-013. Нет тестов на сценарии stock=45/60, 59/90 грядок, 4+2 покрытых → 2, 1:1 корм/продукт, удаление `health01<=0`; наблюдение пробы: культура за 40 суток ни разу не закрылась (stored 800+ даёт излишек над `2·living`) — предмет D-025. |
| 4 | §7 строки 17–18: save-блок fresh/stored по D-017 (два i64 0..2000, сумма <= kFoodCap; номер версии sidecar — текущая версия + 1 на старте задачи по D-017, не фиксированная v14; новый блок дописан в конец, старые версии читаются); остаток порчи ведер в sidecar не пишется (транзиентный), v13 читается как stored=old sc_food, fresh=0, отрицательные/NaN/>cap отклоняются или клампятся, два save байт-в-байт; после load EMA сбрасывается, 3 суток миграция закрыта, затем гейт снова работает; load не меняет суммарный склад и не повторяет оплату культуры | частично | Код v15-блока (`fresh/stored` в конец, reject negative/>cap/сумма>cap/обрезка, v1–v14 читаются, сброс EMA/остатка порчи при load, `culture_upkeep_due_=false`) в этом фиксе не менялся и по чтению соответствует D-017; warmup после load теперь 3 волны (wave day3 = `warmup` в пробе). Round-trip v15/v13, reject-тестов и байт-в-байт проверки в evidence/коммите нет; `ctest 85/85` — старые тесты, `NeonDepths` не проверяют. |
| 5 | §7 строки 19–20: дневная ветка на 1000 жителей / 500 животных / 59 грядках не превышает 5 мс Debug и не хуже baseline более чем на 5%; 1000 животных tick_day < 2 мс; пустые/битые данные (0 грядок, 0 животных, 0 мест культуры, NaN/отрицательный/+inf upkeep) — без падения, клампы, панели показывают 0 или прочерк; follow-up D-020 (частичный платёж, reopen с резервом, потолки 1000/1e6) и D-021 (стоимость maintenance станков) в этой задаче не реализуются | не выполнено | Перф-замера дневной ветки 1000/500/59 ≤5 мс Debug и сравнения с baseline нет: `bench.log` — это probe-сценарий 40 суток (pop 20, 59 грядок), без таймингов и без 1000/500; чисел `tick_day` 1000 животных < 2 мс в evidence нет. Поведенческих тестов на пустые/битые данные нет (код ранних выходов/clamp не менялся). D-020 реализован отдельно в `8169215` (`M47-MAIN-UPKEEP`), D-021 не тронут — ок. |
| 6 | Сборка/зона/атрибуция | выполнено (оговорки) | Build `rc: 0` (00:39:19), `src/main.cpp.o` собирается с `-Wall -Wextra -Werror`, `tile_is_pasture` удалена; `ctest 85/85 rc 0` (00:40:06); `zone` yaml включает `scripts/probe_m47_balance.gd`; проба 59/59. Оговорки: build/test сняты из `build/debug`, а не `checks` (`build/tasks/M47-MAIN-BALANCE`, без `check-godot.sh`); `bench.log` 00:38:57 и `nofarms.log` 00:39:06 сняты ДО зафиксированного build-лога 00:39:19 (формально проба не привязана к этой успешной сборке — переснять после build); баланс-фикс лежит в общем коммите `482db48` вместе с `M47-MAIN-FIRE`. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | `4` | Блокер сборки снят: `tile_is_pasture` удалена, `-Werror` зелёный; выпас через `graze_all` только по покрытию (D-013), warmup `samples <= 3` (3-я волна `warmup`, гейт с 4-х суток), v15-блок и формулы §2.1 согласованы с `get_status` (`sc_food_need=48` при pop 34/корм 3/культура 6/порча 4.81). Минус: фактические числа пробы не попадают в acceptance 8–9 (day3 19, day20 22, day40 34, deaths 16, без грядок starving=0, food до 746) — причина в балансе/существующих смертях, требует D-025. |
| tests | `3` | `ctest 85/85 rc 0`, проба 40 суток с честными 59/59 и summary day 3/20/40 добавлена; но пробa не ассертит пороги (всегда `rc 0`), не печатает причину смертей (только diff `event_log` на день смерти), нет тестов на warmup после load, grazing 4+2→2 / 90→3, культуру 45/60, порчу 100/900→12 и 10/14, round-trip v15/v13/reject; перф дневной ветки (acceptance 19) не измерен. |
| zone | `4` | Зона yaml расширена `scripts/probe_m47_balance.gd` — проба легальна; `src/main.cpp` в зоне; но коммит `482db48` смешивает баланс-фикс с `M47-MAIN-FIRE` (атрибуция размыта), а `main_balance.yaml` правится вне зоны задачи (оркестратор). |
| need | `5` | Нужность высокая: закрывает бесконечный кран еды/воды, fresh/stored-порчу D-019, EMA-гейт с прогревом, труд/покрытие стада, цену культуры и v15-блок; после фиксов механика соответствует D-012/D-013/D-017/D-019. |
| loop/balance | `3` | Механика правильная, но проба показывает: колония теряет 16 человек без голода (`starving=0`, deaths одинаковы в farms=59 и farms=0), без грядок голода не возникает (`starving=0` к 40-м суткам, `sc_food=413`), `sc_food` доходит до 746 > 600 из-за внешних поставок, культура 40 суток не закрывается (`active=3`, `upkeep=240`) при `prod_ema=27..34 < need=46..50`. Целевые числа 44–64 и acceptance 8–9 требуют решения designer D-025 (`M47-BALANCE-TUNE`), не расширения коридора молча. |
| ux/clarity | `4` | Ключи статуса и причины `gate: warmup|reserve|food|water` полные, probe-вывод читаемый (summary day 3/20/40, `final placed=59 requested=59 farms=59`); минус: probe не печатает причину смерти, а evidence-логи не содержат day3/day20 в tail (есть только summary в конце). |

## code

```text
[blocker] снят — `tile_is_pasture` удалена, build `rc: 0` (00:39:19) с
  `-Wall -Wextra -Werror`, `ctest 85/85 rc 0` (00:40:06); `tick_tamed_animals`
  использует `graze_all(kAnimalGrazePasture01)`, `step_migration` —
  `samples <= kMigrationEmaWarmupDays`; зона yaml включает
  `scripts/probe_m47_balance.gd`.

[major] acceptance 8–9 не выполнено фактически (делегировано
  `M47-BALANCE-TUNE`/D-025). Проба 59/59: farms=59 → day3 pop=19 (1 смерть,
  gate=warmup — сам warmup работает), day20 pop=22 (нужно 30–64),
  day40 pop=34 (нужно 44–64), sc_deaths=16 (нужно 0), starving=0;
  farms=0 → day3 food=746, day20 pop=16/food=546/deaths=6, day40 pop=9/
  food=413/starving=0. Смерти 16 одинаковы в обоих сценариях при
  starving=0 → они не от голода/грядок (существующая причина: медицина/
  рейды/суд/старение — probe её пока не атрибутирует). Это не регрессия
  данного фикса (механика D-012/D-013 реализована верно), но acceptance
  задачи не закрыт; до закрытия M47 нужен D-025 с решением по числам/
  формулировке acceptance и, если надо, план правок (зоны/числа).

[major] acceptance 19 не подтверждён: нет замера дневной ветки на 1000
  жителей / 500 животных / 59 грядках ≤5 мс Debug и сравнения с baseline
  (+5%), нет чисел `tick_day` 1000 животных < 2 мс в evidence, нет тестов
  пустых/битых данных. Probe-лог — это 40-суточная проба (pop 20, 59 грядок),
  не перф-бенчмарк. Закрыть perf-замером/`M47-TEST-01` до закрытия M47.

[major] нет поведенческих тестов на новую логику: warmup после load (3 волны
  `warmup`, 4-я по production), grazing `graze_all` (4 покрытых + 2 собаки →
  `sc_herd_feed_per_day==2`, 90 грядок → 3), культура stock=45 → списано 5/
  закрыта таверна/камень не изменён и stock=60 → reopen при 2×, порча
  100/900 → 12 и fresh=10/14 суток, переполнение/sc_food_wasted, round-trip
  v15/v13/reject/байт-в-байт. `ctest 85/85` — старые тесты. Завести в
  `M47-TEST-01`/тестовой задаче (зона `tests/integration/**`).

[minor] `scripts/probe_m47_balance.gd` всегда выходит `rc 0` и не печатает
  причину смерти (только diff `event_log` в день смерти; в логе видны строки
  «суд: порка», а не `resident died (cause)`). Для D-025 добавить в пробу:
  причины смертей (cause/возраст/рейд/медицина), `sc_migrants`, `sc_births`,
  `sc_raids`/`sc_deaths` по дням, `sc_food_external`, `sc_food_wasted`,
  `sc_food_spoiled`, `sc_culture_active/upkeep` — иначе 16 смертей не
  разобрать; при желании — ассерт-порог и `rc != 0` при провале acceptance.

[minor] evidence-гигиена: `bench.log` (00:38:57) и `nofarms.log` (00:39:06)
  сняты раньше зафиксированного build-лога (00:39:19), хотя build в том же
  логе пересобирает `src/main.cpp`; переснять пробу ПОСЛЕ этой сборки.
  Build/test сняты из `build/debug`, а не из `checks`
  (`build/tasks/M47-MAIN-BALANCE`, без `check-godot.sh`). Баланс-фикс лежит
  в общем коммите `482db48` вместе с `M47-MAIN-FIRE` — в отчёте батча
  зафиксировать атрибуцию (или развести коммиты при следующем мерже).

зона: ok (zone yaml расширена `scripts/probe_m47_balance.gd`; `src/main.cpp`
  в зоне; оговорка по смешанному коммиту 482db48 — в minor)
тесты: ok по сборке/регрессиям (85/85), но не хватает тестов acceptance
  8–20 и перф-замера (см. major)
риски: (1) без D-025 целевые числа 44–64/`starving>0` останутся
  невыполненными, а следующий прогон снова упрётся в 16 смертей без
  атрибуции; (2) отсутствие тестов на warmup/grazing/культуру/порчу/v15
  позволит регрессии вернуться незамеченной; (3) перф дневной ветки не
  измерен — при 1000/500 с ростом стада `coverage()` (sort O(n log n) с
  аллокацией) и `get_status`-агрегация могут выйти за 5 мс; (4) `a16a8e4`
  не содержит баланс-фикса — ссылаться на `482db48`.
```

## design

```text
[major] Фактические числа пробы против acceptance 8–9: farms=59 → day3 pop=19
  (смерть 1), day20 22, day40 34, sc_deaths=16, starving=0, sc_food=865;
  farms=0 → day20 pop=16, day40 pop=9, sc_food=413, starving=0, sc_food к
  day3 = 746 > 600 (внешние поставки/караваны). Смерти 16 совпадают в обоих
  сценариях при starving=0 — значит, население течёт не через еду/грядки, а
  через существующую подсистему (медицина/рейды/суд/старость); это не
  регрессия баланс-фикса, но acceptance-числа §2.2 и обещание «без грядок
  голодает и не растёт» не доказаны. Альтернатива: не менять числа/коридор
  молча — designer в `M47-BALANCE-TUNE` (D-025) атрибутирует 16 смертей,
  решает, что править (кнобы/гейт/лечение/смерти/старт/внешние поставки/
  acceptance), обновляет спеку §7 и acceptance; до этого M47-MAIN-BALANCE
  не считается полностью закрытым по acceptance 8–9.

[major] Probe не атрибутирует смерти и не печатает причины: в день смерти
  выводится только diff `event_log` (видны «суд: порка», а не `resident died
  (cause)`), поэтому `sc_deaths=16` нельзя связать с голодом/рейдом/судом/
  медициной автоматически. Для D-025 пробе нужны колонки причин/рейдов/
  мигрантов/рождений/внешних поставок по дням — иначе тюнинг баланса слепой.

[major] Культура в стартовом сценарии фактически не закрывается: stored 700–
  865 даёт излишек над `2·living` (18–68) на все 40 суток (`sc_culture_active=3`,
  `sc_culture_upkeep=240`), даже при `prod_ema=27..34 < need=46..50`. Формула
  D-013 соблюдена, но обещание §3 «держать производство выше 6/сутки или
  дать закрыться» на стартовом запасе не создаёт решения — закрытие
  начнётся только после проедания склада. Решить в D-025 (считать излишек
  от резерва/производства или принять как цену).

[minor] `scripts/probe_m47_balance.gd` полезная 40-суточная проба, но пока не
  проверка для CI: нет ассертов/`rc != 0`, нет перф-таймингов; после D-025
  её стоит закрепить в `M47-TEST-01`.

нужность: высокая — без задачи еда/вода остаются бесконечным краном, миграция
  смотрит на один вчерашний день и kTamedFoodPerDay=6, культура скрыто ест
  камень; фикс закрыл блокер сборки, выпас по покрытию (D-013) и прогрев EMA
  (3-я волна warmup), и механика теперь соответствует принятым решениям.
игровой цикл: усиливает «выживание» (fresh/stored, порча D-019, потолок,
  резерв 2/1), «производство» (6 грядок/8 голов на рабочего, покрытие стада,
  корм 1:1), «люди» (культура только из излишка, порядок закрытия/открытия,
  cushion 2×), «рост» (волна 2–4/сутки только при резервах и прогретой EMA).
  Дублирования с produced/eaten снято расширением тех же счётчиков
  (spoiled/wasted/external).
баланс: «одной кнопки» и бесконечного ресурса нет; механика соответствует
  D-012/D-013, но фактические числа пробы (день 20 = 22, день 40 = 34,
  16 смертей, без грядок starving=0, sc_food=746) не дают целевого коридора
  44–64 и требуют D-025. Плюс культура при stored 700+ не закрывается, а
  16 смертей без голода — главный баланс-риск, который надо атрибутировать
  до тюнинга.
фан: решения игрока — сколько грядок (59 → 10 фермеров из 15 рук), держать
  ли излишек/резерв, платить ли за культуру; цена труда и склада видна в
  J/I/P после UI-задач. Без D-025 игрок увидит непонятную смертность и
  отсутствие голода без ферм — это и есть главный дизайн-долг, вынесенный
  в `M47-BALANCE-TUNE`.
упростить: убрать дублирование полей/алиасов статуса (`sc_herd_covered_`
  пересчитывается, `sc_migration_gate/_reason`, `sc_culture_upkeep_per_day/
  _units`) — если UI не требует оба; в пробе — заменить diff `event_log` на
  явные поля причин смертей; probe печатать summary day 3/20/40 и в `evidence`
  (сейчас summary есть только в tail-конце, что ок).
выбросить: мёртвую `tile_is_pasture` уже удалили — хорошо; ничего из ядра
  баланса не выбрасывать. D-020 реализован в `8169215` отдельно, D-021
  (maintenance станков) — по-прежнему follow-up.
```

## verdict

`approve`

Условие: в `code`/`design` нет `blocker`; блокер сборки снят (`build rc 0`,
`ctest 85/85 rc 0`), выпас по покрытию и warmup (`samples <= 3`) исправлены,
проба честно размещает 59/59 и печатает day 3/20/40, зона расширена под
`scripts/probe_m47_balance.gd`. Открытые `major` — acceptance 8–9 (целевые
числа 30–64/44–64/deaths 0/starving>0 не достигаются; причины смертей и
баланс требуют designer-решения), acceptance 19 (нет перф-замера дневной
ветки) и отсутствие поведенческих тестов — должны быть закрыты отдельными
задачами **до** закрытия M47: `M47-BALANCE-TUNE` (designer, D-025) и
`M47-TEST-01`/перф-замер (tester/perf). До их закрытия M47-MAIN-BALANCE не
считать закрытой по строкам acceptance 8–9 и 19; если оркестратор требует
зелёного acceptance 8–9 прямо на этом этапе без D-025 — вердикт бы был
`needs work`, но это уже решение не кодера, а designer.

## actions

1. Оркестратору перевести `M47-BALANCE-TUNE` из `draft` в работу до закрытия
   M47: designer в D-025 атрибутирует `sc_deaths=16` (одинаковы при farms=59
   и farms=0 и `starving=0`; probe пока печатает только diff `event_log` —
   нужны колонки причин смертей/рейдов/миграций/рождений по дням), объясняет
   `sc_food` day3=746 > 600 без грядок (внешние поставки/караваны + расход),
   решает по целевым числам day3/20/40 и «без грядок» (менять кнобы/гейт/
   старт/культуру или зафиксировать новые числа записью D-025) и синхронизирует
   acceptance/спеку §7; молча коридор 44–64 не расширять.
2. Интегратору/тестеру до закрытия M47: переснять probe `bench.log`/
   `nofarms.log` ПОСЛЕ зафиксированной успешной сборки из `checks`
   (`build/tasks/M47-MAIN-BALANCE`, с `check-godot.sh`), т.к. текущие
   00:38:57/00:39:06 сняты раньше build-лога 00:39:19; в
   `scripts/probe_m47_balance.gd` добавить ассерты (`placed==farms=59`,
   day3/day20/day40 пороги, `rc!=0` при провале) и вывод причин смертей/
   внешних поставок; завести в `M47-TEST-01`/тестовой задаче тесты на warmup
   после load (3 волны `warmup`, 4-я по production), `graze_all` (covered
   4+2 собаки → `sc_herd_feed_per_day==2`, 90 грядок → 3), культуру 45/60,
   порчу 100/900 → 12 и fresh=10/14 суток, переполнение, round-trip
   v15/v13/reject/байт-в-байт и замер дневной ветки 1000/500/59 ≤5 мс Debug
   vs baseline + `tick_day` 1000 животных < 2 мс (acceptance 19).
3. Оркестратору/интегратору: зафиксировать в отчёте батча, что баланс-фикс
   лежит в `482db48` вместе с `M47-MAIN-FIRE` (а `a16a8e4` — только
   reviews/tasks), и что `M47-MAIN-BALANCE` закрывается условно по `approve`
   до закрытия `M47-BALANCE-TUNE`/D-025 и тестово-перф-задачи; ссылку на
   ревью вести на `tasks/reviews/M47-MAIN-BALANCE.482db48.md`; вернуть
   `state` задачи в процесс закрытия только после этих follow-up.

## evidence

- `tasks/evidence/M47-MAIN-BALANCE.worktree.build.log` — `rc: 0` (00:39:19),
  `cmake --build build/debug --target neon_depths -j 2`, `[139/141]
  src/main.cpp.o`, `[140/141]` линковка `libneon_depths.template_debug.dylib`;
  `tile_is_pasture` удалена, `-Wall -Wextra -Werror` проходит. Команда из
  `build/debug`, а не `checks` (`build/tasks/M47-MAIN-BALANCE`).
- `tasks/evidence/M47-MAIN-BALANCE.worktree.test.log` — `rc: 0` (00:40:06),
  `ctest --test-dir build/debug --output-on-failure` → `100% tests passed out
  of 85`, 45.67 s; старые тесты, `NeonDepths` не покрывают.
- `tasks/evidence/M47-MAIN-BALANCE.worktree.bench.log` — `rc: 0` (00:38:57),
  `godot --headless --path godot --script scripts/probe_m47_balance.gd --
  --days=40 --farms=59`; tail: day39 `pop=34 food=891 stored=887 deaths=16
  farms=59 prod_ema=34 need=50 gate=food culture_active=3 upkeep=234`;
  day40 `pop=34 food=865 fresh=0 stored=865 deaths=16 starving=0 water=3000
  prod_ema=28 need=48 spoil=4.8056 farms=59 farmers_needed=10 herders_needed=3
  covered=18 herd_feed=3 culture_upkeep=240 active=3`; `final placed=59
  requested=59 farms=59`; summary `day=3 pop=19 food=746 deaths=1 gate=warmup`,
  `day=20 pop=22 food=710 deaths=6 gate=food`, `day=40 pop=34 food=865
  deaths=16 gate=food`.
- `tasks/evidence/M47-MAIN-BALANCE.worktree.nofarms.log` — `rc: 0`
  (00:39:06), та же проба `--farms=0`: `final placed=0 requested=0 farms=0`;
  summary `day=3 pop=19 food=746 deaths=1 gate=warmup`, `day=20 pop=16
  food=546 deaths=6 gate=food`, `day=40 pop=9 food=413 fresh=0 stored=413
  starving=0 deaths=16 water=3000 prod_ema=12 need=21 spoil=2.2944
  herd_covered=18 herd_feed=3 culture_upkeep=240 active=3`.
- `git show --stat 482db48` — `scripts/probe_m47_balance.gd` (36 +/-),
  `src/main.cpp` (744 изменения вместе с M47-MAIN-FIRE), четыре
  evidence-лога M47-MAIN-BALANCE; `git show a16a8e4` — только
  `tasks/reviews/**` и `tasks/M47/ui_work_status.yaml` (баланс-фикса нет).
  `src/main.cpp`: `tile_is_pasture` удалена (удалённый блок 1245-1267),
  `tick_tamed_animals` — `graze_all(kAnimalGrazePasture01)`,
  `step_migration` — `harvest_ema_.samples <= kMigrationEmaWarmupDays ||
  animal_food_ema_.samples <= kMigrationEmaWarmupDays`.
- Прочитано: `scripts/probe_m47_balance.gd`, `tasks/M47/main_balance.yaml`
  (zone + scripts/probe_m47_balance.gd), `tasks/M47/balance_tune.yaml`
  (draft, designer, D-025, caused_by M47-MAIN-BALANCE), `src/main.cpp`
  (баланс-дифф 482db48 + текущее состояние), DECISIONS/D-024, спека
  `docs/design/m47-balance-food-water.md`.
