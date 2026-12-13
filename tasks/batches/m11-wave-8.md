# Батч m11-wave-8 — еда/вода, легенды в UI, погода

Baseline: `fc3adfb`

| ID | Зона |
|---|---|
| M11-INT-07 | `src/main.cpp`, `CMakeLists.txt` |
| M11-UI-07 | `godot/ui/**` |
| M9-WEATHER-01 | `src/world/weather/**`, `tests/world/weather/**` |

Ключи: `sc_food`, `sc_water`, `sc_fed`, `sc_watered`,
`legend_heroes`, `legend_artifacts`, `legend_sieges`, `legend_recent`.

## Результат (кроме погоды)

- M11-INT-07: запасы еды/воды 600/800, +40/+60 в сутки, кормление/питьё
  через satisfy_need; probe 12000 тиков: pop=179, food=462, water=362,
  fed=538, watered=1038, starving=0, deaths=3 (против 103 без еды).
  LegendsResult в статусе: heroes=7, artifacts=6, sieges=1, recent=5.
  Sidecar v3 сохраняет запасы/кормления, v1/v2 читаются.
- M11-UI-07: панель Y и запасы в G, 9 панелей smoke OK.
- CI 61/61 Debug+ASan.

- M9-WEATHER-01: world_weather (Clear/Cloudy/Rain/Storm/Snow, сезоны 90/360,
  ветер/осадки/temperature_offset_dk); 9 тестов, 10k тиков 0.23–0.26 мс.
- Итог: CTest 63/63.
