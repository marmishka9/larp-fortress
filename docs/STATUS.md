# Статус проекта — 2026-12-14, 09:20

## Коротко

- **78/78 тестов** зелёные в Debug и ASan/UBSan; `scripts/ci.sh` зелёный
  (сборка, тесты, схемы, данные, задачи, clang-format, Godot headless без
  ошибок). **302 дефа / 19 схем**, Godot headless — 0 ERROR, smoke **13 панелей**.
- **Демо играбельно в DF-стиле**: мир **256×256×192** (surface z=160), tick
  20 Гц, save/load, назначения, стройка, добыча/лента/плавка, колония, семьи,
  фауна, погода, события, торговля, аудио.
- **UI (M12–M14, M17–M20)**: fullscreen 1440×900, карта в рамке, `TopBar`
  (дата, Report, погода, сезон, температура), правое кликабельное меню, нижний
  лог и статус, панели (в т.ч. `T` — торговля, `O` — цели, 13 панелей). Курсор рисуется
  фоном в C++ по точной дробной сетке (`advance ≈ 9.03`), зум
  `Ctrl`/`Shift`+колесо, панорама `MMB`/`RMB`, клик по жителю центрирует камеру.
- **DF-глифы**: `♠` деревья, `≈` вода, `"` трава, `*` руда, `☺` житель,
  `☻` рейдер, `+` дверь, `>` лестница; добавлены детерминированные деревья и
  валуны.
- **Назначения и стройка (M14–M15, M23)**: `1/2/3/4/5/6/7` + драг ЛКМ →
  dig/chop/build-wall/build-door/build-floor/build-ramp/remove (лимит 512
  тайлов); стена 2 камня, дверь/пол/лестница — 1 камень, снос возвращает
  материалы.
- **Добыча и склад (M16, v4)**: выход буровых делится между складом и лентой,
  `sc_stone` растёт; sidecar v4 сохраняет камень/дерево.
- **Погода, петиции, семьи (M13, M22)**: `WeatherSystem` + `EventGenerator`
  (`F1`/`F2`, `event_log`), `FamilySystem` + `RelationshipGraph` — пары по
  взаимному мнению ≥ 50, редкие беременности/роды, горе при смерти родителя
  (`sc_families/sc_children/sc_births`). Еда/вода масштабируются с населением
  (20 + 1/житель/сутки) — иначе массовое вымирание.
- **Аудио и сейв (M21)**: процедурный эмбиент + сигналы raid/death/petition
  (`godot/audio/ambient.gd`, `F10` — mute); sidecar **v5** сохраняет
  pending-петицию, `event_log` и могилы, v1–v4 читаются.
- **Мир (M24)**: 256×256×192, генерация ≈ 2.3 с, save 192 МБ ≈ 0.5 с,
  load ≈ 1 с, заставка генерации.
- **Цели (M25)**: 10 целей колонии (население 10/50/100/500, камень 500/1000,
  слитки 100/500, семьи 5, пережить рейд), проверка раз в сутки, один раз
  фиксируется и пишется в `event_log_`; `sc_milestones_done`,
  `milestone_text`/`milestone_done`, панель `O`.
- **Семьи в сейве (M26)**: sidecar **v6** сохраняет браки и детей (индексы
  жителей, `age_days`), после `load()` семьи восстанавливаются; v1–v5 читаются;
  `setup_work()` в `load()` пересоздаёт `worker_ids_` 1:1 с `residents_`.
- Проверки M20–M26: CTest 78/78 Debug+ASan, headless 0 ERROR, smoke 13 панелей;
  пробы: семьи → `fam=10, children=3` к t30000; save/load v6 → `fam 10→10`,
  `children 3→3`; цели → `done=7` (включая «Пережить рейд»); v5-файл читается
  (петиция/могилы на месте, семьи пустые).

## Запуск

```bash
cd ~/Projects/neon-depths
cmake --preset debug && cmake --build build/debug -j
/Applications/Godot.app/Contents/MacOS/Godot --path godot
```

Управление в демо (DF-стиль): `1/2/3/4/5/6/7` + драг ЛКМ — назначения
dig/chop/build-wall/door/floor/ramp/remove, `D` — быстрый коп в центре;
`Ctrl`/`Shift`+колесо — зум, `MMB`/`RMB` — панорама, клик по жителю —
центрировать камеру; `F1`/`F2` — события/погода, `T` — панель торговли,
`O` — цели колонии, `F10` — mute аудио; `Space` — пауза, `+/-` — скорость, `S`/`L` — save/load,
`[`/`]` — срез z, `R` — рейд.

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
| Мир | TileGrid 16³, site gen (биомы/рельеф), ruins templates, global map, chunk residency, zones, path cache, ASCII renderer, save | витрина **256×256×192** (surface z=160): генерация ≈ 2.3 с, save 192 МБ ≈ 0.5 с, load ≈ 1 с, заставка генерации; 20k глифов 2.05 мс; path cache size/region g — исправлено |
| Работы | Designations, construction, hauling, JobBoard | `designate_rect` (лимит 512): dig/chop/wall/door/floor/ramp/remove; стена 2 камня, дверь/пол/лестница — 1 камень, снос возвращает материалы; переноска на станки, p95 <1 мс |
| Жители | Body/Health, Needs/Mood, NeedEffects, schedule, food, justice, family, memorial, mood breaks, skills gain, AI actions, colony events, Relationships, Utility AI | 1000 тел p95 1.08 мс; 1000 жителей AI 0.015 мс; NeedEffects (work_speed 0.2..1.0, blood/consciousness при 0..10, `satisfy_need`) — 22 теста, p95 0.067 мс; в витрине подключены `starving/dehydrated/exhausted`, приём пищи 40 тиков, питьё и **семьи** (FamilySystem + RelationshipGraph); justice/schedule/mood breaks/skills gain — library-only |
| Промышленность | Items, Fluids, Machines, Mining, Logic, Belts (+ подземные), Power | 20k лент 0.196 мс; 1000 узлов 0.014 мс; 10k труб 0.34 мс; 1000 станков 0.68 мс; маршруты `Route` — 20 кейсов, p95 0.28–0.32 мс. В showcase: генератор 5 кВт + батарея, 3 потребителя 600/400/200 Вт, 2 буровые + насос, лента 16 тайлов с плавильней; добыча делится склад/лента, `sc_stone` растёт |
| Бой | Ballistics, Melee, Damage classes/Armor, Threat, Squads, Hostile tactics | 11+13+9+?+5 тестов; 200 снарядов 0.98 мс; 100 отрядов/объектов в бюджете |
| Медицина | `src/entities/medical` | триаж, бинт/давление/жгут, антисептик, операции, заживление, причины смерти; 9 кейсов, p95 0.327 мс; кровь НЕ списывает (владелец — `body::HealthSystem`). В showcase: рейд `R` ранит, медик бинтует, `sc_wounded/sc_treated/sc_deaths/sc_health_avg` |
| Мемориал | `src/sim/memorial` + `src/main.cpp` (M19) | при смерти создаётся `Grave` (имя/год/причина: Starvation/Illness/Violence), `sc_graves`, последняя смерть в `event_log`; ёмкость 1024, могильник не сериализуется |
| Фауна | `src/main.cpp` (M11-INT-05) | 9 животных (4 оленя, 2 кабана, 3 волка), шаг 4 тика; волки кусают жителей через Body/Health (`Bite`, 25 Дж, cooldown 100); демо-проб 12000 тиков → attacks=287; глифы `a`/`b`/`w` |
| Колония | `src/main.cpp` (M11-INT-06/07, M19) | мигранты 5–10 раз в 600 тиков до cap 1000 (Body/Health/WorkSystem); еда/вода **масштабируются с населением: 20 + 1/житель в сутки**, приём пищи 40 тиков (`sc_eating`, без движения), затем Hunger +35; `sc_families/sc_children/sc_births` (проба: `fam=10`, `children=3` к t30000); браки/дети сохраняются в sidecar v6 |
| Экономика | Market (elasticity), Trade graph/Caravans, Factions + diplomacy | 49 товаров; 100 караванов 0.0019 мс/день; 20 фракций 0.015 мс/день |
| Торговля | `src/economy/trade` | полный цикл каравана, маршрут/опоздание, delivery с товаром, ограбление проваливает Delivery/Escort; p95 0.0188 мс/день. В showcase: 2 каравана + 1 контракт, `advance_day` по суткам, панель `T` показывает караваны/контракты/дни |
| Среда | Fire (wind), Gas (vent), Pressure, Radiation, Weather, Ruins | 10k огня/газа/радиации и 40k жидкостей в Debug-бюджетах; `WeatherSystem` тикает в витрине (kind/temp/wind/precip в статусе, `TopBar`), radiation dose getter исправлен |
| История-lite | `src/worldgen/history` | 30 лет: поселения/фракции/войны/эпидемии/миграции + имена; не перезаписывает размеченную карту. В showcase: карта 256×256, seed 20261213 → **21 событие**, 7 фракций, 6 поселений |
| Легенды | `src/worldgen/legends` | герои/артефакты/осады + sagas из `HistoryResult`, 7 тестов, 10k событий < 20 мс; в showcase: `legend_heroes/artifacts/sieges/recent` = 7/6/1 |
| ML | `src/ml/*` | classify (LRU, resync, RU/EN fallback) + command router + dialogue; в главный цикл не подключены |
| Save | `src/save/**` | координатор сейвов, `Archive::bytes`, world round-trip; sidecar витрины **v6** (v4: позиции, Body/Health, `sc_*`, еда/вода, `trade_days`, камень/дерево; v5: pending-петиция, `event_log`, могилы; v6: браки и дети индексами жителей + `age_days`); v1–v5 читаются и мигрируют; `setup_work()` при load восстанавливает `worker_ids_` 1:1 с `residents_`; мир 192 МБ пишется ≈ 0.5 с, читается ≈ 1 с |
| Цели | `src/main.cpp` (M25) | 10 milestones (население 10/50/100/500, камень 500/1000, слитки 100/500, семьи 5, пережить рейд), проверка раз в сутки, одноразовая фиксация + `event_log`; `sc_milestones_done`, `milestone_text`/`milestone_done`, панель `O`; в sidecar не сохраняются |
| Аудио | `godot/audio/ambient.gd` (M21) | процедурный эмбиент + сигналы raid/death/petition, `F10` — mute; генератор может дать ObjectDB leak warning на выходе |
| UI | Godot DF-демо + `ui_bridge` | fullscreen 1440×900, карта в рамке, `TopBar` (дата/Report/погода/сезон/темп), правое кликабельное меню, нижний лог/статус, **13 панелей** (в т.ч. `T` — торговля, `O` — цели); курсор фоном в C++ (дробная сетка, `advance ≈ 9.03`), зум Ctrl/Shift+колесо, панорама MMB/RMB; `ConcreteSimApi` есть, UI читает demo `get_status` |

## Известные ограничения

1. **Modding** готов: Lua 5.4 sandbox, JSON-манифесты/зависимости, staging-загрузка; merge модов поверх базовой базы (`load_with_base`).
2. **ML-клиент** готов, но не подключён к UI-настройкам; command router/dialogue — library-only.
3. **Контент skills**: 40 дефов (все 38 из SPEC + 2 legacy); остальные — следующей content-задачей.
4. **Контрактные методы-заглушки**: `Machine::pending_inputs/consume`,
   `Market::update_daily`, `SignalNetwork`/`PowerGrid` вынесены в субмодули,
   `BeltSegment::update` остался no-op; подсистемы используют свои функции.
5. **Save-формат**: WorldSerializer + sidecar витрины **v6** (v4: позиции,
   Body/Health с ранами/условиями/целостностью тканей, `sc_*`, еда/вода,
   `trade_days`, камень/дерево; v5: pending-петиция, `event_log`, могилы;
   v6: браки и дети индексами жителей + `age_days`).
   **Не сохраняются**: отношения (`RelationshipGraph` — только браки),
   беременность/`days_married`/фокусный навык ребёнка, цели (`milestones`),
   погода, приёмы пищи, фауна, power/mining/belts (пересоздаются),
   история/караваны (пересоздание от seed). v1–v5 читаются; битый sidecar
   отклоняется с fallback.
6. **UI**: DF-экран читает demo `get_status`, а не `ui_bridge::ConcreteSimApi`;
   отдельные экраны легенд/sagas/memorial отсутствуют (только лог/статус).
7. **История-lite** вызывается в витрине (карта 256×256, 30 лет), но глобальная
   симуляция фракций на карте — всё ещё заготовка (Report в TopBar — срез).
8. **Аудио**: процедурный генератор (`godot/audio/ambient.gd`) на выходе может
   давать `ObjectDB instance was leaked` warning — на геймплей не влияет.
9. **Ld warnings**: duplicate static libs из-за циклов «модуль ↔ субмодуль»;
   не ошибки, но стоит почистить.
10. **Perf-бюджеты Debug**: часть бюджетов ослаблена под `-O0`/ASan; реальные
    цифры проверяются в Release-сборке, `medical_perf`/`data_loader` —
    CPU-время/best-of-3.
11. **Library-only после merge-wave**: justice, schedule, food-системы (кроме
    витринного кормления), items, zones, AI actions/skills gain/colony events,
    data hot reload/tag index, combat melee/tactics, economy
    elasticity/graph/diplomacy, world chunk residency/pressure/radiation/fire
    wind/gas vent, worldgen ruins templates/history names/legends sagas, ML —
    собираются и покрыты тестами, но к главному циклу не подключены.
12. **Дублирование типов**: `DeathCause` есть в `body` и `medical`, `GraveCause`
    отдельно в memorial; контрактных `HistoryResult`/`Intent` нет — до задачи
    архитектора. `medical::DeathCause` — только внутри зоны медицины.
13. **Погода в витрине**: автомат тикает и отдаётся в статус/`TopBar`, но его
    влияние на огонь/газ/температуру/растения не применено (world-модули
    library-only).
14. **Торговля автоматическая**: караваны и контракты тикают сами, панель `T`
    только показывает состояние; UI-решений (принять/отклонить сделку) нет.
15. **`Trade::events_`** не ограничен по размеру — вызывающий должен периодически
    очищать (follow-up задача).
16. **Лента: один приёмник** (плавильня), маршруты `Route` в витрине не
    используются; front-only маршрут с неподходящим фильтром даёт пробку.
17. **Mining и энергия**: буровая/насос питаются флагом `set_powered`, их ~500 Вт
    не входят в `sc_power_demand`.
18. **Battery bank** схемой machine не выражается (нет `power_storage_j`/
    `charge_rate_w`) — батарея витрины заведена кодом.
19. **Лимит назначений**: `designate_rect` обрабатывает 512 тайлов за вызов
    (остаток — повторным прямоугольником), лимит отдаётся в `designation_limit`.
20. **Снос возвращает 2 камня независимо от варианта**: дверь/пол/лестница
    стоят 1, но `remove` возвращает `BuildSpec` с `item_count = 2`; проверки
    «это была постройка» на уровне WorkSystem нет.
21. **Еда/вода — фиксированная формула** (20 + 1/житель в сутки): масштабируется
    с населением, но не зависит от еды/воды в мире; на очень длинном горизонте
    состав рациона и склады не моделируются.
22. **Фауна** — 3 вида в витрине (deer/boar/wolf); `elk`/`lynx`/`farm_dog` из
    контента не заспавнены, животные не в sidecar.
23. **`sc_migrants` после load** = `pop − 20` (точный счётчик не в sidecar).
24. **`NeedEffects.work_speed`/`mood_delta`** не подключены к WorkSystem/MoodSystem
    (в витрине работает только флаг `exhausted`).
25. **`item.schema` без лечебного эффекта**: у медицинских предметов эффект
    выражается только тегами — нужен контракт/расширение схемы.
26. **Витрина под новый мир** (256×256×192, surface 160) пересобрана, но часть
    маркеров/точек по-прежнему ставится эвристиками — при смене site-gen их
    позиции нужно проверять глазами.
27. **Цены вариантов стройки в UI не показаны полностью**: `sc_build_cost = 2`
    относится к стене; дверь/пол/лестница (1 камень) видны только в подсказке.
28. **Лимит параллелизма** батча 42 → 18 (далее 18 → 12 → 6): пик 30/42 давал
    CMake-гонки и load average > 30.
29. **Не прогонялось**: 1000 жителей в витрине и полный 30-летний цикл истории
    в связке с колонией; оценки — по бенчам модулей.
30. **Семьи в v6 частичны**: беременность, `days_married` и фокусный навык
    ребёнка не сохраняются; после load пара восстанавливается «холостой», у
    ребёнка пересоздаётся `SkillSystem` (возраст сохраняется).
31. **`sc_births` после load** = число известных детей (счётчик родов не
    сериализуется), поэтому «всего рождений за сессию» теряется.
32. **Цели (M25) не в sidecar**: после `load()` список создаётся заново по
    загруженному состоянию, уже достигнутое может «потеряться», если условие
    перестало выполняться (например, камень потратили).
33. **v6-брак с умершим** восстанавливается как обычный: `dead` не участвует
    в валидации, поэтому вдова/вдовец может снова оказаться в браке после load.
34. **`setup_work()` в `load()`** пересоздаёт доску работ: сохранённые
    назначения теряются, остаются только 24 стартовых dig-задания витрины.

## Следующие шаги

1. Сохранять остатки социальной истории (беременность, `days_married`, навыки
   детей, отношения) и погоду; перевести UI на `ui_bridge::ConcreteSimApi`.
2. Прогон масштабов: 1000 жителей в витрине, полный 30-летний цикл истории,
   бенч `bench_1000`; снять ObjectDB leak warning в аудио.
3. Довести интеграцию library-only зон (justice/schedule/items/zones/world-подсистемы)
   и UI-решения по торговле.
4. Modding: hot reload в демо; ML: OpenAI-совместимый клиент и command router в UI.
5. Save: подключить entities/sim/industry к `Archive`/`FrozenSnapshot`.
6. Content: 38 навыков, рецепты/существа/синдромы, локализация.
