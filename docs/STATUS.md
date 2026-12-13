# Статус проекта — 2026-12-13, 19:45

## Коротко

- **61/61 теста** зелёные в Debug и ASan/UBSan.
- `scripts/ci.sh` зелёный: сборка, тесты, JSON-схемы, данные, задачи, clang-format, Godot headless (без ошибок).
- **Godot-демо играбельно**: ASCII-мир 128×128×96 (витрина), копание, tick 20 Гц, save/load.
- M0–M10 закрыты; батч **M11 wave 1** добавил зоны: медицина
  (`src/entities/medical`), история-lite (`src/worldgen/history`), торговля
  (`src/economy/trade`), ML-классификатор намерений (`src/ml/classify`) и
  UI-панели (`godot/ui/panels.gd`).
- **M11-INT-01/M11-UI-03**: medical + body, history и trade реально подключены
  к главному циклу `src/main.cpp` — 20 жителей с Body/Health, рейд `R` ранит,
  медик бинтует, смерти считаются; история 256×256 на 30 лет и 2 каравана с
  контрактом тикают по суткам; панели `V` (здоровье) и `C` (хроника) в
  `godot/ui/panels.gd`. ML-классификатор остаётся library-only.
- **M11-INT-03/M11-CONTENT-01**: power/mining/belts работают в витрине —
  генератор 5 кВт + батарея + 3 потребителя (600/400/200 Вт), 2 буровые и
  насос, лента 16 тайлов с подачей добычи; контент вырос до **271 дефа**
  (+12 предметов, +12 рецептов, 2 машины `solar_generator`/`smart_distributor`,
  ru/en локализация).
- **m11-wave-5**: у ленты появился приёмник-плавильня (руда снимается с конца,
  `sc_stock_ore` → `sc_stock_bars`/`sc_bars_smelted`, 1 ед./20 тиков,
  production-лог); sidecar **v2** сохраняет Body/Health (раны, условия,
  целостность тканей), `sc_*` и `trade_days`, v1 читается и мигрирует; панель
  `F` «Производство»; зона `src/worldgen/legends` (герои/артефакты/осады);
  контент — **273 дефа**, исправлен `bear.body_plan`, +2 лечебных рецепта.
- **m11-wave-6**: в витрине дикая фауна — 9 животных (4 оленя, 2 кабана,
  3 волка), шаг 4 тика, волки кусают жителей через Body/Health
  (`sc_animals/sc_wolves/sc_animal_attacks`, глифы `a`/`b`/`w`);
  **M5-NEEDS-02** — `NeedEffects` (work_speed 0.2..1.0, `mood_delta`,
  blood/consciousness только при 0..10) и `satisfy_need`, 22 теста;
  **M6-BELT-02** — маршруты `Route` с `filter_item`/`tag_mask`/приоритетами,
  20 кейсов; **M11-CONTENT-03** — `elk`/`lynx`/`farm_dog`, 3 пищевых предмета,
  3 рецепта, контент — **282 дефа**, схемы 19/282.
- **m11-wave-7**: колония растёт — волны 5–10 мигрантов раз в 600 тиков до
  cap 1000, каждый получает Body/Health/WorkSystem; **NeedEffects подключены**:
  `starving/dehydrated/exhausted`, урон blood/consciousness в критической
  полосе, истощённые не двигаются; **M11-UI-06** — панель `G` «Колония»
  (8 панелей smoke OK); **M11-CONTENT-04** — `antipyretic`/`antirad`/
  `oxygen_mask` + 3 рецепта, контент — **288 дефов**, схемы 19/288.
- Проверки M11: **CTest 61/61** Debug+ASan, Godot headless без ERROR, smoke
  **8 панелей**; рейд-проб 3000 тиков → 2 раненых, 16 перевязок, 1 смерть;
  промышленный проб 900 тиков → mined=180, litres=225, working=3; проб
  плавки 900 тиков → ore=37, bars=37, smelted=37, belt=16, waste=0; проб
  фауны 1500 тиков → attacks=45, wounded=5, deaths=0, с рейдом за 3000 тиков
  → attacks=90, deaths=1; проб колонии 5000 тиков → pop=47, migrants=27,
  12000 тиков → pop=179, migrants=159, starving=123, dehydrated=152,
  deaths=103 (save/load v2 сохраняет население и здоровье).

## Запуск

```bash
cd ~/Projects/neon-depths
cmake --preset debug && cmake --build build/debug -j
/Applications/Godot.app/Contents/MacOS/Godot --path godot
```

Управление в демо: `D` — копать в центре, `Space` — пауза, `+/-` — скорость,
`S`/`L` — save/load, `[`/`]` — срез z, `R` — рейд (ранит жителей).

Проверки:

```bash
./scripts/ci.sh
ctest --test-dir build/check --output-on-failure
```

## Что реализовано

| Слой | Модули/тесты | Факты |
|---|---|---|
| Ядро | ECS, TaskPool+TaskGraph, Clock, RNG, EventBus, Profiler | 1000 сущностей × 1000 тиков, golden детерминизм, p95 в бюджете |
| Данные | RegistryStore, TagTable, LocaleTable, DefLoader, Validator | 288 дефов (было 245), 19 схем, загрузка 9.17 мс, 0 unresolved; validate-schemas 19/288; ru/en локализация; data_loader перф — best-of-3 |
| Мир | TileGrid 16³, site gen, global map, ASCII renderer, save | 256³ оценка ~192 МиБ; 20k глифов 2.05 мс; round-trip 1M тайлов |
| Работы | Designations, construction, hauling, JobBoard | dig/build/remove, переноска на станки, p95 <1 мс |
| Жители | Body/Health, Needs/Mood, NeedEffects, Relationships, Skills, Utility AI | 1000 тел p95 1.08 мс; 1000 жителей AI 0.015 мс; 32k рёбер; NeedEffects (work_speed 0.2..1.0, mood_delta, blood/consciousness при 0..10, `satisfy_need`) — 22 теста, 1000 жителей p95 0.067 мс; в витрине подключены: `starving/dehydrated/exhausted`, урон blood/consciousness, истощённые не двигаются |
| Промышленность | Belts, Power, Fluids, Logic, Mining, Machines | 20k лент 0.196 мс; 1000 узлов 0.014 мс; 10k труб 0.34 мс; 1000 станков 0.68 мс; маршруты `Route` (filter_item/tag_mask/priority, split/merge) — 20 кейсов, 20k+150 маршрутов p95 0.28–0.32 мс. В showcase: генератор 5 кВт + батарея 2 МДж/2 кВт, 3 потребителя 600/400/200 Вт (`power_gen=5000, demand=1200, served=1200, battery=50%`), 2 буровые + насос на руде/воде (900 тиков: mined=180, litres=225, working=3), лента 16 тайлов с приёмником-плавильней в конце (900 тиков: ore=37, bars=37, smelted=37, belt=16, waste=0; 1 слиток/20 тиков, production-лог) |
| Бой | Ballistics, Damage/Armor, Squads, Threat, Hostile AI | 11+13+9+?+5 тестов; 200 снарядов 0.98 мс; 100 отрядов/объектов в бюджете |
| Медицина | `src/entities/medical` | триаж, бинт/давление/жгут, антисептик, операции, заживление, причины смерти; 9 кейсов, p95 0.327 мс; по умолчанию кровь НЕ списывает (владелец — `body::HealthSystem`). В showcase: у 20 жителей своё Body/Health, рейд `R` ранит, медик бинтует раз в 10 с, считаются `sc_wounded/sc_treated/sc_deaths/sc_health_avg` |
| Фауна | `src/main.cpp` (M11-INT-05) | 9 животных (4 оленя, 2 кабана, 3 волка), шаг 4 тика, детерминированно от seed; волки идут к ближайшему жителю (12 тайлов) и кусают через Body/Health (`WoundType::Bite`, 25 Дж, cooldown 100 тиков); проба 1500 тиков → attacks=45, wounded=5, deaths=0, с рейдом 3000 тиков → attacks=90, deaths=1; глифы `a`/`b`/`w`, ключи `sc_animals/sc_wolves/sc_animal_attacks` |
| Колония | `src/main.cpp` (M11-INT-06) | мигранты 5–10 раз в 600 тиков до cap 1000, каждый с Body/Health/WorkSystem (`sc_population/sc_population_cap/sc_migrants`); NeedEffects: `sc_starving/sc_dehydrated/sc_exhausted`, blood/consciousness в критической полосе; проба 5000 тиков → pop=47, migrants=27, 12000 тиков → pop=179, migrants=159, starving=123, dehydrated=152, deaths=103; colony-лог на каждой волне; save/load v2 сохраняет население и здоровье |
| Экономика | Market, Trade/Caravans, Factions | 49 товаров; 100 караванов 0.0019 мс/день; 20 фракций 0.015 мс/день |
| Торговля | `src/economy/trade` | полный цикл каравана, маршрут/опоздание, delivery только с товаром, ограбление проваливает Delivery/Escort; p95 0.0188 мс/день (1000 караванов). В showcase: 2 каравана + 1 контракт, `advance_day` ровно при смене суток (1200 тиков), ключи `trade_caravans/contracts/days` |
| Среда | Fire, Gas, Pressure, Radiation, Ruins | 10k огня/газа/радиации и 40k жидкостей в Debug-бюджетах; руины с лутом/узлами |
| История-lite | `src/worldgen/history` | 30 лет: поселения/фракции/войны/эпидемии/миграции, `HistoryEvent`; переиспользует существующие faction-id и не перезаписывает уже размеченную карту. В showcase: карта 256×256, seed 20261213 → 14 событий, 7 фракций, 6 поселений; ключи `history_events/years/factions/settlements/wars/plagues` и `history_recent` |
| Легенды | `src/worldgen/legends` | герои/артефакты/осады из `HistoryResult`, 7 тестов, 10k событий < 20 мс; в UI/главный цикл не подключены |
| ML | `src/ml/classify` | классификатор намерений, LRU, resync после `cancel_stale`, один запрос в полёте, уважает `MlConfig.cache`, детерминированный RU/EN fallback; в главный цикл не подключён |
| UI | Godot ASCII demo | `src/main.cpp` + `godot/ui/ascii_view.gd`, headless tick 20→40→60; 8 панелей `godot/ui/panels.gd` (U/K/E/F/G/V/C/?/H, Esc) читают только `get_status`, чистый оверлей; `V` — здоровье, `C` — хроника, `F` — производство, `G` — колония (население, мигранты, голод/жажда/усталость) |

## Известные ограничения

1. **Modding** готов: Lua 5.4 sandbox, JSON-манифесты/зависимости, staging-загрузка; merge модов поверх базы реализован (`load_with_base`).
2. **ML-клиент** готов, но не подключён к UI-настройкам.
3. **Контент skills**: 40 дефов (все 38 из SPEC + 2 legacy) в SPEC; остальные добавляются content-задачей.
4. **Контрактные методы-заглушки**: `Machine::pending_inputs/consume`,
   `Market::update_daily`, `SignalNetwork`/`PowerGrid` уже вынесены в субмодули,
   но `BeltSegment::update` остался no-op; подсистемы используют свои функции.
5. **Save-формат**: WorldSerializer v1 + sidecar **v2** (часы, жители-позиции, props, счётчики витрины, Body/Health с ранами/условиями/целостностью тканей, `sc_*` M11, `trade_days`); v1 читается и мигрирует. power/mining/belts после load пересоздаются пустыми, история и караваны — детерминированным пересозданием от seed, а не точным состоянием.
6. **UI**: demo-экран + 8 панелей `godot/ui/panels.gd` (U/K/E/F/G/V/C/?/H, Esc);
   панели читают demo `get_status`, а не `ui_bridge::query`/`SimApi`, и это
   оверлей без правок состояния.
7. **История-lite** вызывается в витрине (`src/main.cpp`: карта 256×256,
   30 лет), но панель `C` показывает срез `get_status`; глобальная
   симуляция фракций на карте — всё ещё заготовка.
8. **Звук** не подключён.
9. **Ld warnings** duplicate static libs из-за циклов «модуль ↔ субмодуль»;
   не ошибки, но стоит почистить при случае.
10. **ASan-perf**: бюджеты в санитайзерах ослаблены (100 мс); реальные бюджеты
    проверяются в обычной Debug/Release-сборке.
11. **Интеграция M11**: medical/body, history, trade и промышленность
    подключены к `src/main.cpp` (M11-INT-01/03) и UI (M11-UI-03); sidecar v2
    сохраняет Body/Health и счётчики, но история и караваны восстанавливаются
    детерминированным пересозданием от seed. ML-классификатор остаётся
    library-only.
12. **Дублирование типов**: `DeathCause` определён и в `body`, и в `medical`;
    контрактных типов `HistoryResult`/`Intent` нет — до задачи архитектора.
    `medical::DeathCause` использовать только внутри зоны медицины.
13. **Не в showcase**: ML-классификатор не подключён к вводу игрока
    (medical/history/trade/фауна/колония уже в главном цикле).
14. **UI-панели** (включая `V` здоровье и `C` хроника) используют demo
    `get_status`, а не `ui_bridge::query`/`SimApi`.
15. **Trade `events_`** не ограничен по размеру — вызывающий должен
    периодически очищать/резервировать (follow-up задача).
16. **Лента: один приёмник**: плавильня забирает только с последнего слота
    сегмента; второго приёмника и сортировки в витрине нет — маршруты
    `Route` из M6-BELT-02 в showcase пока не используются. Отдельно:
    front-only маршрут — предмет, которому не подошёл ни один фильтр,
    создаёт пробку на источнике (потерь нет, но и проезда нет).
17. **Mining и учёт энергии**: буровая/насос питаются флагом `set_powered`, их
    ~500 Вт не входят в `sc_power_demand` — баланс витрины считает только
    «машинных» потребителей.
18. **Battery bank схемой machine не выражается**: в схеме нет
    `power_storage_j`/`charge_rate_w`, батарея витрины заведена кодом —
    нужна задача архитектору на расширение схемы.
19. **Контент**: `solar_module` частично дублирует `solar_panel` — дедуп при
    следующей правке данных.
20. **Легенды** (`src/worldgen/legends`) собраны и покрыты 7 тестами, но не
    подключены ни к `src/main.cpp`, ни к UI-панелям.
21. **Фауна в витрине** — 3 вида (deer/boar/wolf из `src/main.cpp`);
    `elk`/`lynx`/`farm_dog` из M11-CONTENT-03 в витрину не заспавнены.
    Животные не входят в sidecar: после `load()` пересоздаются от seed,
    `sc_animal_attacks` сбрасывается.
22. **Нет кормления/питья**: `satisfy_need` в витрине не вызывается, поэтому
    голод и жажда доводят колонию до смерти (проба 12000 тиков → 103 смерти).
    Нужна задача «eat/drink» (склад еды/воды + вызов satisfy_need).
23. **`sc_migrants` после load** = `pop − 20`, а не точный счётчик (он не в
    sidecar); фауна и `sc_animal_attacks` после load пересоздаются от seed.
24. **`NeedEffects.work_speed`** не подключён к WorkSystem — в витрине
    используется только флаг `exhausted` (остановка движения/работ); `mood_delta`
    тоже не применяется к MoodSystem.
25. **`item.schema` не умеет лечебный эффект**: у медицинских предметов
    (`antipyretic`, `antirad`, `oxygen_mask`) эффект выражается только тегами —
    нужен контракт/расширение схемы от архитектора.
26. **ASan-perf**: `medical_perf` переведён на CPU-время/best-of-3 и бюджет
    ASan, `data_loader` — на best-of-3; остальные перф-тесты ещё меряют
    wall-clock.

## Следующие шаги

1. Довести интеграцию M11: точное сохранение истории/торговли (сейчас —
   пересоздание от seed), подключить легенды к UI/главному циклу, перевести
   панели на `ui_bridge::query`/`SimApi` (вместо demo `get_status`),
   подключить ML-классификатор к вводу игрока; мышь, z-уровни.
2. M10-Modding: Lua 5.4 + JSON-моды, sandbox, hot reload.
3. M10-ML: OpenAI-совместимый клиент, кэш/таймауты/fallback, настройки.
4. Save: подключить entities/sim/industry к `Archive`/`FrozenSnapshot`.
5. Content: 38 навыков, больше рецептов/существ/синдромов, локализация.
6. Производительность: бенч `bench_1000` на 1000 жителей, устранить ld-циклы.
