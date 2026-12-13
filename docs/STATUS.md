# Статус проекта — 2026-12-13, 11:20

## Коротко

- **59/59 тестов** зелёные в Debug и ASan/UBSan.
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
- Проверки M11: CTest 59/59, CI Debug+ASan зелёный, Godot headless без ERROR,
  smoke всех 6 панелей; рейд-проб 3000 тиков → 2 раненых, 16 перевязок,
  1 смерть; промышленный проб 900 тиков → mined=180, litres=225, working=3,
  belt=90.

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
| Данные | RegistryStore, TagTable, LocaleTable, DefLoader, Validator | 271 деф (было 245), 19 схем, загрузка 9.17 мс, 0 unresolved; validate-schemas 19/271, data ok 271; ru/en локализация |
| Мир | TileGrid 16³, site gen, global map, ASCII renderer, save | 256³ оценка ~192 МиБ; 20k глифов 2.05 мс; round-trip 1M тайлов |
| Работы | Designations, construction, hauling, JobBoard | dig/build/remove, переноска на станки, p95 <1 мс |
| Жители | Body/Health, Needs/Mood, Relationships, Skills, Utility AI | 1000 тел p95 1.08 мс; 1000 жителей AI 0.015 мс; 32k рёбер |
| Промышленность | Belts, Power, Fluids, Logic, Mining, Machines | 20k лент 0.196 мс; 1000 узлов 0.014 мс; 10k труб 0.34 мс; 1000 станков 0.68 мс. В showcase: генератор 5 кВт + батарея 2 МДж/2 кВт, 3 потребителя 600/400/200 Вт (`power_gen=5000, demand=1200, served=1200, battery=50%`), 2 буровые + насос на руде/воде (проба 900 тиков: mined=180, litres=225, working=3), лента 16 тайлов, добыча на вход каждые 20 тиков (belt=90) |
| Бой | Ballistics, Damage/Armor, Squads, Threat, Hostile AI | 11+13+9+?+5 тестов; 200 снарядов 0.98 мс; 100 отрядов/объектов в бюджете |
| Медицина | `src/entities/medical` | триаж, бинт/давление/жгут, антисептик, операции, заживление, причины смерти; 9 кейсов, p95 0.327 мс; по умолчанию кровь НЕ списывает (владелец — `body::HealthSystem`). В showcase: у 20 жителей своё Body/Health, рейд `R` ранит, медик бинтует раз в 10 с, считаются `sc_wounded/sc_treated/sc_deaths/sc_health_avg` |
| Экономика | Market, Trade/Caravans, Factions | 49 товаров; 100 караванов 0.0019 мс/день; 20 фракций 0.015 мс/день |
| Торговля | `src/economy/trade` | полный цикл каравана, маршрут/опоздание, delivery только с товаром, ограбление проваливает Delivery/Escort; p95 0.0188 мс/день (1000 караванов). В showcase: 2 каравана + 1 контракт, `advance_day` ровно при смене суток (1200 тиков), ключи `trade_caravans/contracts/days` |
| Среда | Fire, Gas, Pressure, Radiation, Ruins | 10k огня/газа/радиации и 40k жидкостей в Debug-бюджетах; руины с лутом/узлами |
| История-lite | `src/worldgen/history` | 30 лет: поселения/фракции/войны/эпидемии/миграции, `HistoryEvent`; переиспользует существующие faction-id и не перезаписывает уже размеченную карту. В showcase: карта 256×256, seed 20261213 → 14 событий, 7 фракций, 6 поселений; ключи `history_events/years/factions/settlements/wars/plagues` и `history_recent` |
| ML | `src/ml/classify` | классификатор намерений, LRU, resync после `cancel_stale`, один запрос в полёте, уважает `MlConfig.cache`, детерминированный RU/EN fallback; в главный цикл не подключён |
| UI | Godot ASCII demo | `src/main.cpp` + `godot/ui/ascii_view.gd`, headless tick 20→40→60; панели `godot/ui/panels.gd` (U/K/E/V/C/?/H, Esc) читают только `get_status`, чистый оверлей; `V` — здоровье жителей, `C` — хроника истории |

## Известные ограничения

1. **Modding** готов: Lua 5.4 sandbox, JSON-манифесты/зависимости, staging-загрузка; merge модов поверх базы реализован (`load_with_base`).
2. **ML-клиент** готов, но не подключён к UI-настройкам.
3. **Контент skills**: 40 дефов (все 38 из SPEC + 2 legacy) в SPEC; остальные добавляются content-задачей.
4. **Контрактные методы-заглушки**: `Machine::pending_inputs/consume`,
   `Market::update_daily`, `SignalNetwork`/`PowerGrid` уже вынесены в субмодули,
   но `BeltSegment::update` остался no-op; подсистемы используют свои функции.
5. **Save-формат**: WorldSerializer v1 + sidecar витрины (часы, жители, рейдеры, props); power/mining/belts после load пересоздаются пустыми. Body/Health жителей, историю и караваны sidecar не хранит — после `load()` они пересоздаются от seed.
6. **UI**: demo-экран + панели `godot/ui/panels.gd` (U/K/E/?/H, Esc);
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
11. **Интеграция M11 wave 1**: medical/body, history и trade подключены к
    главному циклу `src/main.cpp` (M11-INT-01) и UI (M11-UI-03), но их
    состояние не сохраняется: `body`/`health`, история и караваны не покрыты
    sidecar и пересоздаются от seed. ML-классификатор остаётся library-only.
12. **Дублирование типов**: `DeathCause` определён и в `body`, и в `medical`;
    контрактных типов `HistoryResult`/`Intent` нет — до задачи архитектора.
    `medical::DeathCause` использовать только внутри зоны медицины.
13. **Не в showcase**: ML-классификатор не подключён к вводу игрока
    (medical/history/trade уже в главном цикле).
14. **UI-панели** (включая `V` здоровье и `C` хроника) используют demo
    `get_status`, а не `ui_bridge::query`/`SimApi`.
15. **Trade `events_`** не ограничен по размеру — вызывающий должен
    периодически очищать/резервировать (follow-up задача).
16. **Лента без приёмника**: в витрине нет станка-получателя, поэтому лента
    заполняется до плато, а добыча копится в `pending_items` — не теряется, но
    и не потребляется.
17. **Mining и учёт энергии**: буровая/насос питаются флагом `set_powered`, их
    ~500 Вт не входят в `sc_power_demand` — баланс витрины считает только
    «машинных» потребителей.
18. **Battery bank схемой machine не выражается**: в схеме нет
    `power_storage_j`/`charge_rate_w`, батарея витрины заведена кодом —
    нужна задача архитектору на расширение схемы.
19. **Контент**: `solar_module` частично дублирует `solar_panel` — дедуп при
    следующей правке данных.

## Следующие шаги

1. Довести интеграцию M11: сохранять Body/Health, историю и караваны в
   sidecar, перевести панели на `ui_bridge::query`/`SimApi` (вместо demo
   `get_status`), подключить ML-классификатор к вводу игрока; мышь, z-уровни.
2. M10-Modding: Lua 5.4 + JSON-моды, sandbox, hot reload.
3. M10-ML: OpenAI-совместимый клиент, кэш/таймауты/fallback, настройки.
4. Save: подключить entities/sim/industry к `Archive`/`FrozenSnapshot`.
5. Content: 38 навыков, больше рецептов/существ/синдромов, локализация.
6. Производительность: бенч `bench_1000` на 1000 жителей, устранить ld-циклы.
