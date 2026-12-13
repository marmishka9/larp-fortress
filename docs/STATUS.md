# Статус проекта — 2026-12-13, 22:40

## Коротко

- **78/78 тестов** зелёные в Debug и ASan/UBSan; `scripts/ci.sh` зелёный
  (сборка, тесты, схемы, данные, задачи, clang-format, Godot headless без
  ошибок), **302 дефа / 19 схем**, Godot headless — 0 ERROR, smoke **11 панелей**.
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
- **merge-wave (M11 wave 8)**: слиты и собираются зоны — core (ECS views,
  events replay, work-stealing tasks, RNG streams, prof scopes), data (registry
  versions, tag index, locale plural, validator diagnostics, loader hot reload),
  industry (items/fluids/machines/mining/logic, подземные ленты), combat (melee,
  damage classes, threat, squad, hostile tactics), economy (market elasticity,
  trade graph, diplomacy), world (chunk residency, zones, path cache, pressure,
  radiation, fire wind, gas vent, weather), worldgen (site biomes, ruins
  templates, history names, legends sagas), save coordinator,
  `ui_bridge::ConcreteSimApi`, ml command router + dialogue, sim (schedule, food,
  justice, family, memorial, mood breaks, skills gain, AI actions, colony events),
  content (flora, mushrooms, allergy, medicine, food) — контент **302 дефа**.
  Многие из них пока library-only (см. ограничения).
- Исправления merge-wave: `data_validate` на пустом наборе, path cache
  (size/region g), radiation dose getter, `save::Archive::bytes` + core `-O2`,
  ASan-бюджеты перф-тестов.
- Проверки M11: **CTest 78/78** Debug+ASan, Godot headless без ERROR, smoke
  **11 панелей**; рейд-проб 3000 тиков → 2 раненых, 16 перевязок, 1 смерть;
  промышленный проб 900 тиков → mined=180, litres=225, working=3; проб
  плавки 900 тиков → ore=37, bars=37, smelted=37, belt=16, waste=0; проб
  фауны 1500 тиков → attacks=45, wounded=5, deaths=0; демо-проб 12000 тиков →
  `pop=179, food=469, water=375, fed=531, watered=1025, power=5000/1200,
  mined=400, bars=400, wounded=3, deaths=2, animals=9, attacks=287,
  history=21, legends=7/6/1`.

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
| Ядро | ECS + views, events replay, work-stealing TaskPool, RNG streams, prof scopes, Clock, EventBus | 1000 сущностей × 1000 тиков, golden детерминизм, p95 в бюджете; replay событий и RNG-стримы детерминированы по seed |
| Данные | RegistryStore (версии), TagIndex, LocaleTable (plural), DefLoader (hot reload), Validator (diagnostics) | **302 дефа**, 19 схем, 0 unresolved; validate-schemas 19/302; ru/en локализация; data_loader перф — best-of-3 |
| Мир | TileGrid 16³, site gen (биомы/рельеф), ruins templates, global map, chunk residency, zones, path cache, ASCII renderer, save | 256³ оценка ~192 МиБ; 20k глифов 2.05 мс; round-trip 1M тайлов; path cache size/region g — исправлено |
| Работы | Designations, construction, hauling, JobBoard | dig/build/remove, переноска на станки, p95 <1 мс |
| Жители | Body/Health, Needs/Mood, NeedEffects, schedule, food, justice, family, memorial, mood breaks, skills gain, AI actions, colony events, Relationships, Utility AI | 1000 тел p95 1.08 мс; 1000 жителей AI 0.015 мс; NeedEffects (work_speed 0.2..1.0, blood/consciousness при 0..10, `satisfy_need`) — 22 теста, p95 0.067 мс; в витрине подключены `starving/dehydrated/exhausted` + кормление/питьё; новые sim-модули — library-only |
| Промышленность | Items, Fluids, Machines, Mining, Logic, Belts (+ подземные), Power | 20k лент 0.196 мс; 1000 узлов 0.014 мс; 10k труб 0.34 мс; 1000 станков 0.68 мс; маршруты `Route` (filter/priority, split/merge) — 20 кейсов, p95 0.28–0.32 мс. В showcase: генератор 5 кВт + батарея, 3 потребителя 600/400/200 Вт, 2 буровые + насос, лента 16 тайлов с плавильней |
| Бой | Ballistics, Melee, Damage classes/Armor, Threat, Squads, Hostile tactics | 11+13+9+?+5 тестов; 200 снарядов 0.98 мс; 100 отрядов/объектов в бюджете |
| Медицина | `src/entities/medical` | триаж, бинт/давление/жгут, антисептик, операции, заживление, причины смерти; 9 кейсов, p95 0.327 мс; кровь НЕ списывает (владелец — `body::HealthSystem`). В showcase: рейд `R` ранит, медик бинтует, `sc_wounded/sc_treated/sc_deaths/sc_health_avg` |
| Фауна | `src/main.cpp` (M11-INT-05) | 9 животных (4 оленя, 2 кабана, 3 волка), шаг 4 тика; волки кусают жителей через Body/Health (`Bite`, 25 Дж, cooldown 100); демо-проб 12000 тиков → attacks=287; глифы `a`/`b`/`w` |
| Колония | `src/main.cpp` (M11-INT-06/07) | мигранты 5–10 раз в 600 тиков до cap 1000 (Body/Health/WorkSystem); еда/вода 600/800 старт, +40/+60 в сутки, кормление `satisfy_need`; демо-проб 12000 тиков → pop=179, food=469, water=375, fed=531, watered=1025, wounded=3, deaths=2; colony/food-логи |
| Экономика | Market (elasticity), Trade graph/Caravans, Factions + diplomacy | 49 товаров; 100 караванов 0.0019 мс/день; 20 фракций 0.015 мс/день |
| Торговля | `src/economy/trade` | полный цикл каравана, маршрут/опоздание, delivery с товаром, ограбление проваливает Delivery/Escort; p95 0.0188 мс/день. В showcase: 2 каравана + 1 контракт, `advance_day` по суткам |
| Среда | Fire (wind), Gas (vent), Pressure, Radiation, Weather, Ruins | 10k огня/газа/радиации и 40k жидкостей в Debug-бюджетах; radiation dose getter исправлен |
| История-lite | `src/worldgen/history` | 30 лет: поселения/фракции/войны/эпидемии/миграции + имена; не перезаписывает размеченную карту. В showcase: карта 256×256, seed 20261213 → **21 событие**, 7 фракций, 6 поселений |
| Легенды | `src/worldgen/legends` | герои/артефакты/осады + sagas из `HistoryResult`, 7 тестов, 10k событий < 20 мс; в showcase: `legend_heroes/artifacts/sieges/recent` = 7/6/1 |
| ML | `src/ml/*` | classify (LRU, resync, RU/EN fallback) + command router + dialogue; в главный цикл не подключены |
| Save | `src/save/**` | координатор сейвов, `Archive::bytes`, world round-trip 1M тайлов; sidecar витрины **v3** (позиции, Body/Health, счётчики, еда/вода, `trade_days`); v1/v2 читаются |
| UI | Godot ASCII demo + `ui_bridge` | `src/main.cpp` + `godot/ui/*.gd`, headless tick 20→40→60; **11 панелей** (U/K/E/F/G/V/C/?/H, Esc); `ConcreteSimApi` в `ui_bridge`, панели пока читают demo `get_status` |

## Известные ограничения

1. **Modding** готов: Lua 5.4 sandbox, JSON-манифесты/зависимости, staging-загрузка; merge модов поверх базы реализован (`load_with_base`).
2. **ML-клиент** готов, но не подключён к UI-настройкам.
3. **Контент skills**: 40 дефов (все 38 из SPEC + 2 legacy) в SPEC; остальные добавляются content-задачей.
4. **Контрактные методы-заглушки**: `Machine::pending_inputs/consume`,
   `Market::update_daily`, `SignalNetwork`/`PowerGrid` уже вынесены в субмодули,
   но `BeltSegment::update` остался no-op; подсистемы используют свои функции.
5. **Save-формат**: WorldSerializer + sidecar витрины **v3** (позиции, Body/Health с ранами/условиями/целостностью тканей, `sc_*` M11, еда/вода, `trade_days`); v1/v2 читаются и мигрируют. Координатор сейвов и `Archive::bytes` есть, но **не все новые системы сериализуются**: power/mining/belts после load пересоздаются пустыми, история/караваны — детерминированным пересозданием от seed, новые sim/industry/world-модули в сейв не входят.
6. **UI**: demo-экран + **11 панелей** `godot/ui/*.gd` (U/K/E/F/G/V/C/?/H, Esc);
   панели читают demo `get_status`, а не `ui_bridge::ConcreteSimApi` — оверлей
   без правок состояния, перевод панелей на SimApi ещё впереди.
7. **История-lite** вызывается в витрине (`src/main.cpp`: карта 256×256,
   30 лет), но панель `C` показывает срез `get_status`; глобальная
   симуляция фракций на карте — всё ещё заготовка.
8. **Звук** не подключён.
9. **Ld warnings** duplicate static libs из-за циклов «модуль ↔ субмодуль»;
   не ошибки, но стоит почистить при случае.
10. **ASan-perf**: бюджеты в санитайзерах ослаблены (100 мс); реальные бюджеты
    проверяются в обычной Debug/Release-сборке.
11. **Интеграция M11**: medical/body, history, legends, trade, промышленность,
    фауна и колония подключены к `src/main.cpp` и UI; sidecar v3 сохраняет
    Body/Health, население и запасы, но история и караваны восстанавливаются
    детерминированным пересозданием от seed.
12. **Дублирование типов**: `DeathCause` определён и в `body`, и в `medical`;
    контрактных типов `HistoryResult`/`Intent` нет — до задачи архитектора.
    `medical::DeathCause` использовать только внутри зоны медицины.
13. **Library-only после merge-wave**: к главному циклу пока не подключены
    core/ECS views, events replay, work-stealing tasks, RNG streams, prof scopes;
    data registry versions/tag index/locale plural/loader hot reload; industry
    items/fluids/logic/подземные ленты; combat melee/damage classes/threat/squad/
    hostile tactics; economy market elasticity/trade graph/diplomacy; world
    chunk residency/zones/path cache/pressure/radiation/fire wind/gas vent/
    weather; worldgen site biomes/ruins templates/history names/legends sagas;
    save coordinator; `ui_bridge::ConcreteSimApi`; ml command router + dialogue;
    sim schedule/food/justice/family/memorial/mood breaks/skills gain/AI
    actions/colony events; content flora/mushrooms/allergy.
14. **UI-панели** переход на `ui_bridge::ConcreteSimApi` ещё не сделан (см. 6);
    легенды/sagas и memorial показываются только через `get_status`, отдельных
    экранов нет.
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
20. **Легенды** (`src/worldgen/legends`) подключены к витрине через
    `get_status` (`legend_heroes/artifacts/sieges/recent` = 7/6/1), но
    отдельной UI-панели и sagas в главном цикле пока нет.
21. **Фауна в витрине** — 3 вида (deer/boar/wolf из `src/main.cpp`);
    `elk`/`lynx`/`farm_dog` из контента не заспавнены. Животные не входят в
    sidecar: после `load()` пересоздаются от seed, `sc_animal_attacks`
    сбрасывается.
22. **Производство еды/воды фиксировано** (40/60 в игровые сутки) и не
    масштабируется с населением: при pop ≈ 180 запасы ещё положительны за счёт
    стартовых 600/800, но на долгом горизонте колония будет голодать — нужен
    рост производства от населения или доставки.
23. **`sc_migrants` после load** = `pop − 20`, а не точный счётчик (он не в
    sidecar).
24. **`NeedEffects.work_speed`** не подключён к WorkSystem — в витрине
    используется только флаг `exhausted`; `mood_delta` тоже не применяется к
    MoodSystem.
25. **`item.schema` не умеет лечебный эффект**: у медицинских предметов
    (`antipyretic`, `antirad`, `oxygen_mask`) эффект выражается только тегами —
    нужен контракт/расширение схемы от архитектора.
26. **Сайт с рельефом/биомами** (worldgen site biomes/ruins templates) может
    требовать подстройки витрины: демо-карта и маркеры ставились под прежний
    генератор, часть тайлов/точек может сместиться.
27. **Лимит параллелизма** батча снижен 42 → 18 (далее 18 → 12 → 6): пик 30/42
    давал CMake-гонки и load average > 30. Слоты кодеров заполняются по мере
    освобождения.
28. **ASan-perf**: бюджеты в санитайзерах ослаблены (100 мс) и точечно
    подкручены; `medical_perf` и `data_loader` — CPU-время/best-of-3, остальные
    перф-тесты ещё меряют wall-clock.

## Следующие шаги

1. Довести интеграцию M11: подключить library-only зоны (см. ограничение 13) к
   главному циклу и UI, точное сохранение истории/торговли (сейчас —
   пересоздание от seed), панель легенд/sagas, перевод панелей на
   `ui_bridge::ConcreteSimApi`; мышь, z-уровни.
2. M10-Modding: Lua 5.4 + JSON-моды, sandbox, hot reload.
3. M10-ML: OpenAI-совместимый клиент, кэш/таймауты/fallback, настройки.
4. Save: подключить entities/sim/industry к `Archive`/`FrozenSnapshot`.
5. Content: 38 навыков, больше рецептов/существ/синдромов, локализация.
6. Производительность: бенч `bench_1000` на 1000 жителей, устранить ld-циклы.
