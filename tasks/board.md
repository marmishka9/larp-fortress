# Доска задач

Статусы: `draft → ready → in_progress → review → done` / `blocked`.

WIP: один агент — одна задача. Батч — не больше 6 кодеров.

## Этап 0 — Агентная фабрика

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| T0.1 | Скелет репозитория и git | done | wave-0 | корень |
| T0.2 | Протокол AGENTS.md | done | wave-1 | `AGENTS.md` |
| T0.3 | Определения агентов | done | wave-1 | `.opencode/agents/**` |
| T0.4 | Схема задач, доска, шаблон | done | wave-1 | `tasks/**` |
| T0.5 | Скрипты разработки | done | wave-1 | `scripts/**` |
| T0.6 | Сборка и hello-world | done | wave-2 | CMake, cmake/**, src/main.cpp, godot/**, third_party/** |
| T0.7 | CI на трёх ОС | done | wave-3 | `.github/**` |
| T0.8 | Контракты v0 и схемы | done | wave-2 | `include/contracts/**`, `data/schema/**` |
| T0.9 | Заглушки и цели | done | wave-3 | `src/**` |
| T0.10 | Headless-бенч | done | wave-3 | `tools/bench/**` |
| T0.11 | Тестовый каркас | draft | wave-5 | `tests/**` |
| T0.12A | Dry-run A: модуль A | draft | wave-6 | `src/dryrun/a/**` |
| T0.12B | Dry-run B: модуль B | draft | wave-6 | `src/dryrun/b/**` |
| T0.12C | Dry-run C: модуль C | draft | wave-6 | `src/dryrun/c/**` |
| T0.12D | Dry-run: проверка процесса | draft | wave-7 | `tasks/dryrun/**` |

## Этапы 1–12

Задачи создаются оркестратором перед этапом, по одной YAML-задаче на файл в
`tasks/M<N>/`. Доска обновляется после каждого батча.

## Этап 1 — Скелет ядра

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M1-ECS-01 | ECS-обёртки и пулы | done | m1-wave-1 | `src/core/ecs/**` |
| M1-TASKS-01 | Пул потоков и граф | done | m1-wave-1 | `src/core/tasks/**` |
| M1-TIME-01 | Тик и календарь | done | m1-wave-1 | `src/core/time/**` |
| M1-EVENTS-01 | Шина событий | in_progress | m1-wave-2 | `src/core/events/**` |
| M1-RNG-01 | RNG и фазы | done | m1-wave-2 | `src/core/rng/**` |
| M1-PROF-01 | Профилирование | done | m1-wave-2 | `src/core/prof/**` |
| M1-TESTS-01 | Интеграция ядра | draft | m1-wave-3 | `tests/integration/core/**` |

## Этап 1.5 — Тонкий срез

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| SPK-CORE-01 | 32³, копание, ASCII, save/load | done | spike-core | `src/spike/**` |
| SPK-E2E-01 | E2E и инварианты | done | spike-e2e | `tests/spike/e2e/**` |

## Этап 2 — Данные

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M2-REG-01 | RegistryStore и Registry | done | m2-wave-1 | `src/data/registry/**` |
| M2-TAGS-01 | TagTable | done | m2-wave-1 | `src/data/tags/**` |
| M2-LOC-01 | Локализация | done | m2-wave-1 | `src/data/loc/**` |
| M2-CONTENT-01 | Контент-пак v0 | in_progress | m2-wave-1 | `data/**` |
| M2-LOAD-01 | Загрузчик JSON | done | m2-wave-2 | `src/data/loader/**` |
| M2-VAL-01 | Целостность/reachability | done | m2-wave-3 | `src/data/validate/**` |

## Этап 3 — Мир

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M3-TILE-01 | Тайлы и чанки | done | m3-wave-1 | `src/world/tile/**` |
| M3-GEN-01 | Генерация участка | done | m3-wave-2 | `src/worldgen/site/**` |
| M3-GLOBAL-01 | Глобальная карта | done | m3-wave-2 | `src/worldgen/global/**` |
| M3-RENDER-01 | ASCII-буфер | done | m3-wave-2 | `src/render/glyph/**` |
| M3-SAVE-01 | Сохранение мира | done | m3-wave-3 | `src/save/world/**` |

## Этап 4 — Пути и работы

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M4-PATH-01 | A* и PathSearch | done | m4-wave-1 | `src/world/path/**` |
| M4-JOBS-01 | Доска работ | done | m4-wave-1 | `src/sim/jobs/**` |
| M4-WORK-01 | Работы/стройка/переноска | done | m4-wave-2 | `src/sim/work/**` |

## Этап 5 — Жители (начало)

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M5-BODY-01 | Тела и раны | done | m5-wave-1 | `src/entities/body/**` |
| M5-NEEDS-01 | Потребности/стресс | done | m5-wave-1 | `src/sim/needs/**` |
| M5-REL-01 | Отношения | done | m5-wave-1 | `src/sim/relations/**` |
| M5-AI-01 | Utility AI | done | m5-wave-2 | `src/sim/ai/**` |
| M5-SKILLS-01 | Навыки | done | m5-wave-2 | `src/sim/skills/**` |

## Этап 6 — Промышленность (начало)

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M6-BELT-01 | Конвейеры | done | m6-wave-1 | `src/industry/belts/**` |
| M6-POWER-01 | Энергосеть | done | m6-wave-1 | `src/industry/power/**` |
| M6-FLUIDS-01 | Трубы | done | m6-wave-1 | `src/industry/fluids/**` |


## Этап 7 — Бой

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M7-BALLISTICS-01 | Баллистика | done | m7-wave-1 | `src/combat/projectile/**` |
| M7-MED-01 | Медицина: триаж/кровь/инфекции/операции | done | m11-wave-1 | `src/entities/medical/**` |



## Этап 9 — Среда

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M9-FIRE-01 | Огонь/дым | done | m9-wave-1 | `src/world/fire/**` |

## Этап 8 — Экономика/мир

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M8-MARKET-01 | Рынок | done | m8-wave-1 | `src/economy/market/**` |
| M8-HIST-01 | История-lite: 30 лет | done | m11-wave-1 | `src/worldgen/history/**` |
| M8-TRADE-02 | Караваны и контракты | done | m11-wave-1 | `src/economy/trade/**` |
| M8-UI-02 | Панели жителей/работ/энергии | done | m11-wave-1 | `godot/ui/**` |








## Этап 10 — Моды/ML

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M10-ML-01 | HTTP ML-клиент | done | m10-wave-1 | `src/ml/client/**` |
| M10-ML-02 | Классификатор намерений + fallback | done | m11-wave-1 | `src/ml/classify/**` |
| M11-INT-01 | Витрина: здоровье/медицина, история, караваны | done | m11-wave-3 | `src/main.cpp` |
| M11-UI-03 | UI: панели здоровья и хроники | done | m11-wave-3 | `godot/ui/**` |
| M11-INT-03 | Витрина: энергосеть/добыча/ленты | done | m11-wave-4 | `src/main.cpp` |
| M11-CONTENT-01 | Тех-контент 2040-х | done | m11-wave-4 | `data/items/**`, `data/recipes/**`, `data/machines/**`, `locales/**` |
| M11-INT-05 | Витрина: фауна и нападения | done | m11-wave-6 | `src/main.cpp` |
| M5-NEEDS-02 | Эффекты потребностей | done | m11-wave-6 | `src/sim/needs/**` |
| M6-BELT-02 | Сортировка и маршруты лент | done | m11-wave-6 | `src/industry/belts/**` |
| M11-CONTENT-03 | Новая фауна и еда | done | m11-wave-6 | `data/creatures/**`, `data/items/**`, `data/recipes/**` |
| M11-INT-06 | Рост колонии и последствия потребностей | done | m11-wave-7 | `src/main.cpp` |
| M11-UI-06 | UI: панель колонии G | done | m11-wave-7 | `godot/ui/**` |
| M11-CONTENT-04 | Медицина: жаропонижающее/антирад/маска | done | m11-wave-7 | `data/items/**`, `data/recipes/**` |
| M11-INT-07 | Еда/вода и легенды в статусе | done | m11-wave-8 | `src/main.cpp`, `CMakeLists.txt` |
| M11-UI-07 | UI: еда/вода и легенды Y | done | m11-wave-8 | `godot/ui/**` |
| M9-WEATHER-01 | Погода: сезоны/дождь/ветер | done | m11-wave-8 | `src/world/weather/**` |
| M11-INT-04 | Витрина: плавильня, sidecar v2 | done | m11-wave-5 | `src/main.cpp` |
| M11-UI-05 | UI: панель производства F | done | m11-wave-5 | `godot/ui/**` |
| M8-LEGENDS-01 | Легенды-lite | done | m11-wave-5 | `src/worldgen/legends/**` |
| M11-CONTENT-02 | Фауна/синдромы/лечение | done | m11-wave-5 | `data/creatures/**`, `data/syndromes/**`, `data/recipes/**` |
| M11-TEST-01 | Стабилизация перф-тестов | done | m11-wave-5 | `tests/entities/medical/**`, `tests/data/loader/**` |


