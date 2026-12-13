# Батч m11-wave-4 — автоматизация витрины и тех-контент

Baseline: `04ed5b5`

| ID | Зона |
|---|---|
| M11-INT-03 | `src/main.cpp` |
| M11-CONTENT-01 | `data/items/**`, `data/recipes/**`, `data/machines/**`, `locales/**` |

Проверки: сборка, CTest, Godot headless; content — validate-data.

## Результат

- M11-INT-03: power/mining/belts создаются в `setup_industry()`, тикают,
  связаны: 2 буровые + насос, лента 16 тайлов, добыча подаётся каждые 20
  тиков. Probe 900 тиков: power 5000/1200/1200 W, battery 54.5%, mined=180,
  litres=225, belt=90. Save/load пересоздаёт системы.
- M11-CONTENT-01: 271 деф (+26): 12 предметов, 12 рецептов, 2 машины,
  ru/en; validate-schemas 19/271, data_validate обновлён на 271.
- CTest 59/59, CI Debug+ASan зелёный, Godot headless без ERROR.

## Ограничения

- У ленты нет приёмника: плато, добыча копится в `pending_items`.
- 500 Вт добычи не входят в `sc_power_demand` (питание флагом).
- Battery bank требует полей схемы machine (`power_storage_j` и т.п.) —
  задача архитектора.
