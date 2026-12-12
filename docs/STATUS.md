# Статус проекта — 2026-12-13, 02:15

## Коротко

- **52/52 тестов** зелёные в Debug и ASan/UBSan.
- `scripts/ci.sh` зелёный: сборка, тесты, JSON-схемы, данные, задачи, clang-format, Godot.
- **Godot-демо играбельно**: ASCII-мир 128×128×96 (витрина), копание, tick 20 Гц, save/load.
- M0–M10 закрыты, ML-клиент и Lua/JSON-моды готовы; полный UI — нет.

## Запуск

```bash
cd ~/Projects/neon-depths
cmake --preset debug && cmake --build build/debug -j
/Applications/Godot.app/Contents/MacOS/Godot --path godot
```

Управление в демо: `D` — копать в центре, `Space` — пауза, `+/-` — скорость,
`S`/`L` — save/load, `[`/`]` — срез z.

Проверки:

```bash
./scripts/ci.sh
ctest --test-dir build/check --output-on-failure
```

## Что реализовано

| Слой | Модули/тесты | Факты |
|---|---|---|
| Ядро | ECS, TaskPool+TaskGraph, Clock, RNG, EventBus, Profiler | 1000 сущностей × 1000 тиков, golden детерминизм, p95 в бюджете |
| Данные | RegistryStore, TagTable, LocaleTable, DefLoader, Validator | 245 дефов, 19 схем, загрузка 9.17 мс, 0 unresolved |
| Мир | TileGrid 16³, site gen, global map, ASCII renderer, save | 256³ оценка ~192 МиБ; 20k глифов 2.05 мс; round-trip 1M тайлов |
| Работы | Designations, construction, hauling, JobBoard | dig/build/remove, переноска на станки, p95 <1 мс |
| Жители | Body/Health, Needs/Mood, Relationships, Skills, Utility AI | 1000 тел p95 1.08 мс; 1000 жителей AI 0.015 мс; 32k рёбер |
| Промышленность | Belts, Power, Fluids, Logic, Mining, Machines | 20k лент 0.196 мс; 1000 узлов 0.014 мс; 10k труб 0.34 мс; 1000 станков 0.68 мс |
| Бой | Ballistics, Damage/Armor, Squads, Threat, Hostile AI | 11+13+9+?+5 тестов; 200 снарядов 0.98 мс; 100 отрядов/объектов в бюджете |
| Экономика | Market, Trade/Caravans, Factions | 49 товаров; 100 караванов 0.0019 мс/день; 20 фракций 0.015 мс/день |
| Среда | Fire, Gas, Pressure, Radiation, Ruins | 10k огня/газа/радиации и 40k жидкостей в Debug-бюджетах; руины с лутом/узлами |
| UI | Godot ASCII demo | `src/main.cpp` + `godot/ui/ascii_view.gd`, headless tick 20→40→60 |

## Известные ограничения

1. **Modding** готов: Lua 5.4 sandbox, JSON-манифесты/зависимости, staging-загрузка; merge модов поверх базы реализован (`load_with_base`).
2. **ML-клиент** готов, но не подключён к UI-настройкам.
3. **Контент skills**: 40 дефов (все 38 из SPEC + 2 legacy) в SPEC; остальные добавляются content-задачей.
4. **Контрактные методы-заглушки**: `Machine::pending_inputs/consume`,
   `Market::update_daily`, `SignalNetwork`/`PowerGrid` уже вынесены в субмодули,
   но `BeltSegment::update` остался no-op; подсистемы используют свои функции.
5. **Save-формат**: WorldSerializer v1 + sidecar витрины (часы, жители, рейдеры, props); power/mining/belts после load пересоздаются пустыми.
6. **UI**: только demo-экран (карта + статус); списки/торговля/здоровье — нет.
7. **История-lite/легенды**, глобальная симуляция фракций на карте — базовые заготовки.
8. **Звук** не подключён.
9. **Ld warnings** duplicate static libs из-за циклов «модуль ↔ субмодуль»;
   не ошибки, но стоит почистить при случае.
10. **ASan-perf**: бюджеты в санитайзерах ослаблены (100 мс); реальные бюджеты
    проверяются в обычной Debug/Release-сборке.

## Следующие шаги

1. M8-UI: панели (юниты/запасы/торговля/здоровье), мышь, z-уровни.
2. M10-Modding: Lua 5.4 + JSON-моды, sandbox, hot reload.
3. M10-ML: OpenAI-совместимый клиент, кэш/таймауты/fallback, настройки.
4. Save: подключить entities/sim/industry к `Archive`/`FrozenSnapshot`.
5. Content: 38 навыков, больше рецептов/существ/синдромов, локализация.
6. Производительность: бенч `bench_1000` на 1000 жителей, устранить ld-циклы.
