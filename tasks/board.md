# Доска задач

Статусы: `draft → ready → in_progress → review → done` / `blocked`.

WIP: один агент — одна задача. Батч — 2–18 кодеров (лимит и порядок
деградации — `AGENTS.md` §4).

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
| M1-EVENTS-01 | Шина событий | done | m1-wave-2 | `src/core/events/**` |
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
| M2-CONTENT-01 | Контент-пак v0 | done | m2-wave-1 | `data/**` |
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



## Merge-wave: 30+ параллельных задач (2026-12-13)

Все зоны слиты и проверены: CTest 78/78 Debug+ASan, 302 дефа, Godot headless OK.

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M1-ECS-02 | ECS: views и групповая итерация | done | merge-wave | `src/core/ecs/**<br>tests/core/ecs/**` |
| M1-EVENTS-02 | События: детерминированный replay | done | merge-wave | `src/core/events/**<br>tests/core/events/**` |
| M1-PROF-02 | Профилировщик: scopes и экспорт | done | merge-wave | `src/core/prof/**<br>tests/core/prof/**` |
| M1-RNG-02 | RNG: независимые потоки | done | merge-wave | `src/core/rng/**<br>tests/core/rng/**` |
| M1-TASKS-02 | Задачи: work-stealing и приоритеты | done | merge-wave | `src/core/tasks/**<br>tests/core/tasks/**` |
| M10-ML-03 | ML: роутер текстовых команд с fallback | done | merge-wave | `src/ml/classify/**<br>tests/ml/classify/**` |
| M10-ML-04 | ML-диалоги жителей с fallback | done | merge-wave | `src/ml/dialogue/**<br>tests/ml/dialogue/**` |
| M10-MOD-03 | Моды: hot reload Lua и API данных | done | merge-wave | `src/modding/**<br>mods/**<br>tests/modding/**` |
| M10-UI-BRIDGE-01 | UI-мост: конкретный SimApi и очередь команд | done | merge-wave | `src/ui_bridge/**<br>tests/ui_bridge/**` |
| M11-CONTENT-05 | Флора, синдромы и еда: лесные ресурсы | done | merge-wave | `data/plants/**<br>data/syndromes/**<br>data/recipes/**<br>locales/**` |
| M11-CONTENT-06 | Еда и аллергия: закрыть грибную дыру | done | merge-wave | `data/items/**<br>data/conditions/**<br>data/recipes/**<br>locales/**` |
| M11-UI-09 | UI: журнал событий N | done | merge-wave | `godot/ui/**` |
| M11-UI-08 | UI: мини-карта M | done | merge-wave | `godot/ui/**` |
| M2-DATA-03 | Данные: hot reload дефов | done | merge-wave | `src/data/loader/**<br>tests/data/loader/**` |
| M2-LOC-02 | Локализация: fallback и множественные | done | merge-wave | `src/data/loc/**<br>tests/data/loc/**` |
| M2-REG-02 | Реестр: версии и атомарная замена | done | merge-wave | `src/data/registry/**<br>tests/data/registry/**` |
| M2-TAGS-02 | Теги: индекс запросов | done | merge-wave | `src/data/tags/**<br>tests/data/tags/**` |
| M2-VAL-02 | Валидация: диагностика и быстрый отчёт | done | merge-wave | `src/data/validate/**<br>tests/data/validate/**` |
| M3-CHUNK-02 | Чанки: residency и LRU-стриминг | done | merge-wave | `src/world/tile/**<br>tests/world/tile/**` |
| M3-RENDER-02 | Рендер: палитры и диапазоны глифов | done | merge-wave | `src/render/glyph/**<br>tests/render/glyph/**` |
| M3-RUINS-02 | Руины: шаблоны, лут и связность | done | merge-wave | `src/worldgen/ruins/**<br>tests/worldgen/ruins/**` |
| M3-SAVE-02 | Сейвы: координатор и ModuleSerializer | done | merge-wave | `src/save/**<br>tests/save/**` |
| M3-SITE-02 | Участок: биомы, жилы и вода | done | merge-wave | `src/worldgen/site/**<br>tests/worldgen/site/**` |
| M4-PATH-02 | Пути: кэш и иерархический поиск | done | merge-wave | `src/world/path/**<br>tests/world/path/**` |
| M4-ZONES-01 | Складские зоны и фильтры | done | merge-wave | `src/world/zones/**<br>tests/world/zones/**` |
| M5-AI-02 | AI: выбор действий по потребностям | done | merge-wave | `src/sim/ai/**<br>tests/sim/ai/**` |
| M5-FAMILY-01 | Семьи: пары, дети и медленный рост | done | merge-wave | `src/sim/family/**<br>tests/sim/family/**` |
| M5-FOOD-01 | Еда: общий склад, столовая и приём пищи | done | merge-wave | `src/sim/food/**<br>tests/sim/food/**` |
| M5-JUSTICE-01 | Правосудие: преступления, следствие и приговор | done | merge-wave | `src/sim/justice/**<br>tests/sim/justice/**` |
| M5-MEMORIAL-01 | Память мёртвых: могилы и скорбь | done | merge-wave | `src/sim/memorial/**<br>tests/sim/memorial/**` |
| M5-MOOD-02 | Психика: срывы и восстановление | done | merge-wave | `src/sim/mood/**<br>tests/sim/mood/**` |
| M5-REL-02 | Отношения: соцвзаимодействия и память | done | merge-wave | `src/sim/relations/**<br>tests/sim/relations/**` |
| M5-SCHEDULE-01 | Расписания и смены жителей | done | merge-wave | `src/sim/schedule/**<br>tests/sim/schedule/**` |
| M5-SKILLS-02 | Навыки: рост, обучение и ржавчина | done | merge-wave | `src/sim/skills/**<br>tests/sim/skills/**` |
| M6-BELT-03 | Ленты: подземные и слияние | done | merge-wave | `src/industry/belts/**<br>tests/industry/belts/**` |
| M6-FLUIDS-02 | Трубы: насосы, клапаны и давление | done | merge-wave | `src/industry/fluids/**<br>tests/industry/fluids/**` |
| M6-ITEMS-01 | Предметы: качество, порча и операции со стеками | done | merge-wave | `src/industry/items/**<br>tests/industry/items/**` |
| M6-LOGIC-02 | Логика: сенсоры, таймеры и счётчики | done | merge-wave | `src/industry/logic/**<br>tests/industry/logic/**` |
| M6-MACHINES-02 | Станки: очередь рецептов и производство | done | merge-wave | `src/industry/machines/**<br>tests/industry/machines/**` |
| M6-MINING-02 | Добыча: жилы, качество и истощение | done | merge-wave | `src/industry/mining/**<br>tests/industry/mining/**` |
| M6-POWER-02 | Энергия: солнечный профиль и приоритетное отключение | done | merge-wave | `src/industry/power/**<br>tests/industry/power/**` |
| M7-DAMAGE-02 | Урон: броня, переломы и слои | done | merge-wave | `src/combat/damage/**<br>tests/combat/damage/**` |
| M7-HOSTILE-02 | Враждебный ИИ: укрытия и фокус | done | merge-wave | `src/combat/hostile_ai/**<br>tests/combat/hostile_ai/**` |
| M7-MELEE-01 | Ближний бой: достижимость, парирование, уклонение | done | merge-wave | `src/combat/melee/**<br>tests/combat/melee/**` |
| M7-SQUAD-02 | Отряды: построения и приказы | done | merge-wave | `src/combat/squad/**<br>tests/combat/squad/**` |
| M7-THREAT-02 | Угрозы: масштабирование рейдов | done | merge-wave | `src/combat/threat/**<br>tests/combat/threat/**` |
| M8-EVENTS-01 | События колонии: петиции, беженцы и предложения | done | merge-wave | `src/sim/colony_events/**<br>tests/sim/colony_events/**` |
| M8-FACTIONS-02 | Фракции: дипломатия и войны | done | merge-wave | `src/economy/factions/**<br>tests/economy/factions/**` |
| M8-HISTORY-03 | История: имена, династии и детали войн | done | merge-wave | `src/worldgen/history/**<br>tests/worldgen/history/**` |
| M8-LEGENDS-03 | Легенды: саги и родословные | done | merge-wave | `src/worldgen/legends/**<br>tests/worldgen/legends/**` |
| M8-MARKET-02 | Рынок: эластичность и дефицит | done | merge-wave | `src/economy/market/**<br>tests/economy/market/**` |
| M8-TRADE-03 | Торговля: граф маршрутов и расписание | done | merge-wave | `src/economy/trade/**<br>tests/economy/trade/**` |
| M9-FIRE-02 | Огонь: ветер, топливо и дым | done | merge-wave | `src/world/fire/**<br>tests/world/fire/**` |
| M9-GAS-02 | Газ: диффузия и вентиляция | done | merge-wave | `src/world/gas/**<br>tests/world/gas/**` |
| M9-PRESSURE-02 | Давление: выравнивание и пробоины | done | merge-wave | `src/world/pressure/**<br>tests/world/pressure/**` |
| M9-RADIATION-02 | Радиация: дозы и защита | done | merge-wave | `src/world/radiation/**<br>tests/world/radiation/**` |

## M12–M20 — DF-интерфейс и игровой цикл (2026-12-14)

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M12-UI-01 | DF-интерфейс: карта/меню/лог/курсор | done | m12-ui | `godot/ui/**` |
| M12-MAIN-01 | Тайлы/курсор/DF-глифы/окно | done | m12-ui | `src/main.cpp`, `godot/main.tscn`, `godot/project.godot` |
| M13-INT-01 | Погода и события колонии | done | m13 | `src/main.cpp` |
| M13-UI-01 | Погода/петиции в UI, F1/F2 | done | m13 | `godot/ui/**` |
| M13-CONTENT-01 | Локализация событий/погоды | done | m13 | `locales/**` |
| M14-INT-01 | Назначения прямоугольником | done | m14 | `src/main.cpp` |
| M14-UI-01 | Режимы 1/2/3/4 и драг | done | m14 | `godot/ui/**` |
| M15-INT-01 | Склад камня/дерева, стена 2 камня | done | m15 | `src/main.cpp` |
| M15-UI-02 | Запасы в меню | done | m15 | `godot/ui/**` |
| M16-INT-01 | Добыча на склад, save v4 | done | m16 | `src/main.cpp` |
| M16-UI-03 | Зум и панорама | done | m16 | `godot/ui/**` |
| M17-UI-01 | Кликабельное DF-меню | done | m17 | `godot/ui/**` |
| M18-WORK-01 | Очередь завершений работ | done | m18 | `src/sim/work/**` |
| M18-UI-02 | Клик по жителю центрирует камеру | done | m18 | `godot/ui/**` |
| M19-INT-01 | Еда по времени, могилы | done | m19 | `src/main.cpp` |
| M19-UI-02 | Едят/могилы в UI | done | m19 | `godot/ui/**` |
| M20-UI-01 | Панель торговли T | done | m20 | `godot/ui/**` |

## M21–M23 и масштаб мира (2026-12-14)

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M21-AUDIO-01 | Процедурный эмбиент/сигналы, F10 | done | m21 | `godot/audio/**`, `godot/ui/main.gd` |
| M21-SAVE-02 | Sidecar v5: петиция/лог/могилы | done | m21 | `src/main.cpp` |
| M22-INT-01 | Семьи, браки, роды, горе | done | m22 | `src/main.cpp` |
| M22-UI-01 | Семьи/дети в G и меню | done | m22 | `godot/ui/**` |
| M23-INT-01 | Двери/полы/лестницы | done | m23 | `src/main.cpp` |
| M23-UI-01 | Режимы 5/6/7 | done | m23 | `godot/ui/**` |
| M24-WORLD-01 | Мир 256×256×192, surface 160 | done | world | `src/main.cpp` |
| M24-UI-01 | Заставка генерации мира | done | world | `godot/ui/main.gd` |

## M25–M26 — цели и save v6

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M25-INT-01 | Цели колонии: milestones | done | m25 | `src/main.cpp` |
| M25-UI-01 | Панель целей O | done | m25 | `godot/ui/**` |
| M26-SAVE-03 | Save v6: браки/дети | done | m26 | `src/main.cpp` |

## M27 — фермы

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M27-INT-01 | Фермы: грядки и урожай | done | m27 | `src/main.cpp` |
| M27-UI-01 | Режим 8 и sc_farms | done | m27 | `godot/ui/**` |

## M28 — save v7, культуры, 1000 жителей

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M28-INT-01 | Save v7: фермы | done | m28 | `src/main.cpp` |
| M28-FOOD-02 | Модель роста культур | done | m28 | `src/sim/food/**` |
| M28-PERF-01 | 1000 жителей p95 0.67 мс | done | m28 | `tests/perf/**` |
| M28-CONTENT-01 | Пшеница/овощи/семена/рецепты | done | m28 | `data/**`, `locales/**` |
| M28-WORK-02 | Метка «построено игроком» | done | m28 | `src/sim/work/**` |

## M29 — звук, панели, моды, погода, рендер, право, save

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M29-AUDIO-02 | ObjectDB leak, громкость/mute | done | m29 | `godot/audio/**`, `godot/ui/main.gd` |
| M29-UI-02 | Панель хозяйства J | done | m29 | `godot/ui/**` |
| M29-MOD-02 | Пример мода crops | done | m29 | `src/modding/**`, `mods/**` |
| M29-WEATHER-02 | Влажность и множитель роста | done | m29 | `src/world/weather/**` |
| M29-RENDER-03 | Фоны воды, CP437-глифы | done | m29 | `src/render/glyph/**` |
| M29-JUSTICE-02 | Нападения и приговоры | done | m29 | `src/sim/justice/**` |
| M29-SAVE-04 | Archive-хелперы | done | m29 | `src/save/**` |

## M30 — работы, отношения, могилы, медицина, склад, события

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M30-JOBS-02 | Захват/освобождение работ | done | m30 | `src/sim/jobs/**` |
| M30-REL-02 | Соцсобытия и забывание | done | m30 | `src/sim/relations/**` |
| M30-MEM-02 | Сводки и хронология могил | done | m30 | `src/sim/memorial/**` |
| M30-MED-02 | Очередь лечения | done | m30 | `src/entities/medical/**` |
| M30-ZONES-02 | Резервы складских зон | done | m30 | `src/world/zones/**` |
| M30-EVENTS-02 | Болезнь и порча урожая | done | m30 | `src/sim/colony_events/**` |
| M30-SKILLS-02 | Обучение и ржавчина | done | m30 | `src/sim/skills/**` |
| M30-MOOD-02 | Затухание мыслей | done | m30 | `src/sim/mood/**` |
| M30-MARKET-02 | История цен и объёмов | done | m30 | `src/economy/market/**` |

## M31 — животные, культура, фермы в витрине

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M31-ANIMALS-01 | Приручение и охрана животных | done | m31 | `src/sim/animals/**` |
| M31-CULTURE-01 | Храмы, таверны, праздники | done | m31 | `src/sim/culture/**` |
| M31-INT-01 | Культуры в витрине, save v8 | done | m31 | `src/main.cpp`, `CMakeLists.txt` |
| M31-CONTENT-02 | Локализация болезней/порчи | done | m31 | `locales/**` |

## M32 — save v9, правосудие, животные, культура

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M32-SAVE-05 | Save v9: отношения, беременность, навыки детей | done | m32 | `src/main.cpp` |
| M32-FAM-04 | Взрослые дети и лимит рождений | done | m32 | `src/sim/family/**` |
| M32-ANIMALS-03 | Кормление снижает голод, безопасный порог | done | m32 | `src/sim/animals/**` |
| M32-PERF-02 | 1000 тел + соцсвязи в перф-тесте | done | m32 | `tests/perf/**` |
| M32-INT-02 | Правосудие и очередь лечения в витрине | done | m32 | `src/main.cpp`, `CMakeLists.txt` |
| M32-UI-05 | Панели L/P/I | done | m32 | `godot/ui/**` |
| M32-INT-03 | Животные и культура в витрине | in_progress | m32 | `src/main.cpp`, `CMakeLists.txt` |

## M33 — save v10, животные, правосудие, баланс

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M33-BAL-01 | Еда/вода без бонуса за население | done | m33 | `src/main.cpp` |
| M33-FAM-05 | adult выводится из возраста | done | m33 | `src/sim/family/**` |
| M33-SAVE-06 | Save v10: животные и культура | done | m33 | `src/main.cpp` |
| M33-ANIMALS-04 | Молоко/яйца и разведение | done | m33 | `src/sim/animals/**` |
| M33-JUSTICE-03 | Дела об убийстве | done | m33 | `src/sim/justice/**` |
| M33-UI-06 | Производство еды в J | done | m33 | `godot/ui/**` |

## M34 — продукция и убийства в витрине

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M34-INT-01 | Молоко/яйца в еду, Murder-дела | done | m34 | `src/main.cpp` |
| M34-UI-07 | Молоко/яйца и убийства в панелях | done | m34 | `godot/ui/**` |
| M34-INT-02 | Разведение животных в витрине | done | m34 | `src/main.cpp` |
| M34-JUSTICE-05 | Восстановление дел для сейва | done | m34 | `src/sim/justice/**` |
| M34-SAVE-07 | Save v11: дела и сроки тюрьмы | done | m34 | `src/main.cpp` |

## M35 — диалоги NPC

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M35-INT-01 | Локальный fallback get_dialogue | done | m35 | `src/main.cpp`, `CMakeLists.txt` |
| M35-UI-01 | Панель разговора Q | done | m35 | `godot/ui/**` |

## M36 — социальная память и UI

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M36-INT-01 | Дневное старение и память ссор | done | m36 | `src/main.cpp` |
| M36-UI-02 | Беременности/очередь в J | done | m36 | `godot/ui/panels.gd` |
| M36-SAVE-08 | Save v12: память отношений | done | m36 | `src/main.cpp` |

## M37 — социальная жизнь и фиксы ревью

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M37-INT-01 | Ежедневная социальная жизнь | done | m37 | `src/main.cpp` |
| M37-FIX-01 | Живое население, вода насосов, стены | done | m37 | `src/main.cpp` |
| M37-FIX-02 | Ссоры/изгнание/внешние жертвы | done | m37 | `src/main.cpp` |
| M37-SAVE-09 | Save v13: кулдаун и стадо 512 | done | m37 | `src/main.cpp` |
| M37-FIX-03 | Все рёбра отношений в save | done | m37 | `src/main.cpp` |

## M38 — торговля и бой

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M38-TRADE-01 | Караваны привозят еду/камень | done | m38 | `src/main.cpp` |
| M38-UI-03 | Поставки караванов в T | done | m38 | `godot/ui/panels.gd` |
| M38-COMBAT-01 | Жители дают сдачи рейдерам | done | m38 | `src/main.cpp` |

## M39 — обход препятствий рейдерами

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M39-RAID-01 | Рейдеры обходят валуны/стены | done | m39 | `src/main.cpp` |

## M40–M41 — труд, модули, контент

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M40-LABOR-01 | Фермы/скот требуют рабочих | done | m40 | `src/main.cpp` |
| M40-UI-04 | Фермеры/пастухи в J | done | m40 | `godot/ui/panels.gd` |
| M41-WORK-02 | O(1) индексы работ | done | m41 | `src/sim/work/**` |
| M41-JUSTICE-06 | Кражи и штрафы | done | m41 | `src/sim/justice/**` |
| M41-CULTURE-02 | Содержание и посещаемость | done | m41 | `src/sim/culture/**` |
| M41-ANIMALS-05 | Выпас и загон | done | m41 | `src/sim/animals/**` |
| M41-MODDING-03 | Второй пример мода | done | m41 | `src/modding/**`, `mods/**` |
| M41-ML-02 | MlConfig/offline fallback | done | m41 | `src/ml/**` |
| M41-DATA-01 | Репа/рожь/серп, 321 деф | done | m41 | `data/**`, `locales/**` |

## M42–M46 — доработки по ревью и свободный батч (2026-12-16)

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| M42-INT-01 | Культура: upkeep в гейте миграции, оплата из излишка, обратимое закрытие, скрипты | done | m46-rework | `src/main.cpp`, `scripts/**` |
| M43-BODY-01 | Шрамы: снимок ранения, heal по снимку, 10k перф | done | m46-rework | `src/entities/body/**` |
| M43-FOOD-03 | Порча: единая модель `FoodDef::spoilage_s`, аддитивность | done | m46-rework | `src/sim/food/**` |
| M43-MACHINES-02 | Обслуживание: повторный maintain, окно от навыка | done | m46-rework | `src/industry/machines/**` |
| M43-SCHEDULE-02 | Смены: перф реальных расписаний, канонический сезон | done | m46-rework | `src/sim/schedule/**` |
| M44-ANIMALS-06 | Выпас: отзыв `pasture01` при отказе загона | done | m46-rework | `src/sim/animals/**` |
| M44-CULTURE-03 | Культура: день посещаемости, единый mood-бюджет | done | m46-rework | `src/sim/culture/**` |
| M44-DATA-03 | Репа: мост `make_turnip_seeds`, солома пшеницы | done | m46-rework | `data/**` |
| M44-JUSTICE-07 | Кражи: лимит улик 8 для всех типов, тесты | done | m46-rework | `src/sim/justice/**` |
| M44-MODDING-04 | Моды: восстановлен межмодовый hot reload | done | m46-rework | `tests/modding/**`, `mods/**` |
| M46-DATA-01 | Данные: хмель wild, эль/assembler, локаль | done | m46-rework | `data/**`, `locales/**` |
| M46-TESTDATA-01 | Тест данных без хардкода 338 | done | m46-rework | `tests/data/validate/**` |
| M46-ECON-01 | Экономика: штраф только игроку, нейтралы без дотации | done | m46-rework | `src/economy/**` |
| M46-FIRE-01 | Огонь: repeat=0, O(1) douse, заполненный bench | done | m46-rework | `src/world/fire/**` |
| M46-MED-01 | Медицина: ancestor death_cause, fever, parity шрамов | done | m46-rework | `src/entities/medical/**` |
| M46-TEST-01 | Тесты: run_scenario, soak, golden min | done | m46-rework | `tests/{perf,golden,integration}/**`, `tools/scenarios/**` |
| M46-UI-01 | UI: окно по метрикам, selftest панелей, кэш миникарты | done | m46-rework | `godot/ui/**` |
| M46-WORK-01 | Работы: farm не Job, возврат Unreachable, O(1) индекс | done | m46-rework | `src/sim/work/**` |
| M46-MAIN-01 | Свободное улучшение витрины `main.cpp` | draft | — | `src/main.cpp` |

Открытые follow-up: `M46-MAIN-01` не начат; M43-FOOD-03/UI/FIRE/BODY закрыты повторным ревью; спеки M47 — `docs/design/m47-*.md`, решения D-006…D-022 (все приняты).

## M47 — follow-up из ревью батча `m46-rework`: 7 done + draft

| ID | Задача | Статус | Причина | Зона |
|---|---|---|---|---|
| M47-MED-FOLLOWUP | Медицина: линковка `entities_body`, квантование лихорадки, ампутация | done | M46-MED-01 | `src/entities/medical/**`, `tests/entities/medical/**` |
| M47-ECON-LATE | Экономика: штраф опоздания, константы, кольцо 40 дней, кламп груза | done | M46-ECON-01 | `src/economy/**`, `tests/economy/**` |
| M47-DATA-FOLLOWUP | Данные: fox/spring_flood, `skill:farming`, текст эля, тест-порог 332 | done | M46-DATA-01 | `data/**`, `locales/**`, `tests/data/validate/**` |
| M47-MAIN-UPKEEP | Витрина: решения D-020 в `main.cpp` и проба 60000 тиков (UI/тесты — в `M47-UI-UPKEEP`/`M47-TEST-UPKEEP`) | draft | M42-INT-01 | `src/main.cpp`, `scripts/probe_m42_culture.gd` |
| M47-UI-FOLLOWUP | UI: тесты Tab/resize/active_title, перф `_compose`, кэш миникарты | done | M46-UI-01 | `godot/ui/**` |
| M47-WORK-FOLLOWUP | Работы: границы `retry()`/backoff, счётчик `created` | done | M46-WORK-01 | `src/sim/work/**`, `tests/sim/work/**` |
| M47-CULTURE-FOLLOWUP | Культура: тесты мутации места/tuning, сведение перф-теста | done | M44-CULTURE-03 | `src/sim/culture/**`, `tests/sim/culture/**` |
| M47-JUSTICE-FOLLOWUP | Правосудие: граница 8+1 улик, in-memory round-trip Theft | done | M44-JUSTICE-07 | `src/sim/justice/**`, `tests/sim/justice/**` |
| M47-SCHEDULE-CONTRACT | Архитектор: экспорт `assign_shift`/`ActivityQuery` в контракт и `sim/ai` | draft | M43-SCHEDULE-02 | `include/contracts/sim.hpp` |
| M47-MODDING-CONTRACT | Архитектор: контрактный defs-binding `LuaHost` | draft | M44-MODDING-04 | `include/contracts/modding.hpp` |
| M47-CI-PERF | CI/перф: легитимация `0eeacdb` — TSAN_ENABLED-допуски и Debug/ASan бюджеты с перф-логом | draft | batch-m47-followups | `tests/**`, `docs/PERFORMANCE.md` |
| M47-CULTURE-EXTRA | Культура: тесты повторного `daily_bonus` после мутации и add_venue/set_quality/set_capacity | draft | M47-CULTURE-FOLLOWUP | `tests/sim/culture/**` |
| M47-JUSTICE-EXTRA | Правосудие: текст static_assert, переименование in-memory roundtrip-теста, evidence | draft | M47-JUSTICE-FOLLOWUP | `src/sim/justice/**`, `tests/sim/justice/**` |
| M47-UI-EXTRA | UI: тип в `_scalar_key`, selftest `invalidate_caches`, медианный perf-assert | draft | M47-UI-FOLLOWUP | `godot/ui/panels.gd`, `godot/ui/selftest_panels.gd` |
| M47-DATA-TESTCLEAN | Данные: тест-валидатор без мёртвых веток/скана каталогов, решение по `spring_flood` | draft | M47-DATA-FOLLOWUP | `tests/data/validate/**`, `data/events/**` |
| M47-ECON-EXTRA | Торговля: комментарий про cap 0.30, тест `max_delay_days=0`, порог `trade_perf` | draft | M47-ECON-LATE | `src/economy/trade/**`, `tests/economy/trade/**` |
| M47-UI-UPKEEP | UI: строки содержания культуры и выпаса в панелях I/P | draft | M42-INT-01 | `godot/ui/panels.gd`, `godot/ui/selftest_panels.gd` |
| M47-TEST-UPKEEP | Тесты интеграции: содержание культуры, reopen, гейт миграции | draft | M42-INT-01 | `tests/integration/**` |

Спеки M47: `docs/design/m47-{player-loop-goals,fire-showcase,balance-food-water,trade-market,health-scars-justice}.md`; решения D-006…D-022.

## M47 — волна 1 (19 задач в `tasks/M47/`; `M47-ARCH-01` — review, остальные draft)

`M47-FOOD-01`, `M47-ANIMALS-01`, `M47-ECON-TRADE-01`, `M47-ECON-MARKET-01`,
`M47-FIRE-01`, `M47-ARCH-01` (review), `M47-BODY-01`, `M47-MED-01`,
`M47-LOOP-01`, `M47-CONTENT-01`, `M47-UI-HUD-01`, `M47-UI-PANELS-01`,
`M47-UI-START-01`, `M47-MAIN-FIRE`, `M47-MAIN-TRADE`, `M47-MAIN-HEALTH`,
`M47-MAIN-BALANCE`; плюс `M47-MAIN-WORK`, `M47-UI-WORKSTATUS`
(`godot/ui/panels.gd`, `godot/ui/selftest_panels.gd`, зависит от `M47-UI-PANELS-01`).
`M47-MED-EXTRA` отдельно не заведена — acceptance допуска 1e-6 и границ dt по
D-022 добавлен в `M47-MED-01`; `M47-MAIN-UPKEEP` разделён на
`M47-UI-UPKEEP`/`M47-TEST-UPKEEP`. Всего в `tasks/M47/` 37 YAML (7 done,
1 review, 29 draft). Спеки и решения: `docs/design/m47-*.md`, D-006…D-022.
Батч follow-up закрыт: `tasks/batches/m47-followups.md`.

## M47 — волна 1 (2026-12-17)

Закрыты (approve): `M47-ARCH-01`, `M47-FOOD-01`, `M47-ANIMALS-01`, `M47-FIRE-01`,
`M47-ECON-TRADE-01`, `M47-ECON-MARKET-01`, `M47-CONTENT-01`, `M47-MED-01`,
`M47-BODY-01`, `M47-LOOP-01`, `M47-MAIN-BALANCE` (условно, D-025),
`M47-MAIN-WORK`, `M47-UI-START-01`, `M47-UI-HUD-01`, `M47-UI-PANELS-01`,
`M47-UI-WORKSTATUS`. В работе/needs work: `M47-MAIN-FIRE` (`M47-TEST-FIRE`),
`M47-CI-PERF`, `M47-MAIN-UPKEEP`. Draft: `M47-MAIN-HEALTH`, `M47-MAIN-TRADE`,
`M47-UI-UPKEEP`, `M47-MAIN-BALANCE`-спутники (`M47-BALANCE-TUNE`,
`M47-TEST-BALANCE`), `M47-TEST-LOOP-01`, `M47-BALANCE-TUNE`. Батч:
`tasks/batches/m47-wave1.md`; CI-лог `tasks/evidence/m47-wave1.ci.log`.
