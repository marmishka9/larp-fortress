# Батч m11-wave-3 — вертикальный срез: здоровье, история, торговля в витрине

Baseline: `c162a26`
Маркер: `$TMPDIR/neon-depths-marker-m11-wave-3`

## Задачи

| ID | Зона | Зависимость |
|---|---|---|
| M11-INT-01 | `src/main.cpp` | M7-MED-01, M8-HIST-01, M8-TRADE-02 |
| M11-UI-03 | `godot/ui/**` | ключи статуса из M11-INT-01 |

## Согласованные ключи статуса

`sc_wounded`, `sc_treated`, `sc_deaths`, `sc_health_avg`,
`history_events`, `history_years`, `history_factions`,
`history_settlements`, `history_wars`, `history_plagues`, `history_recent`,
`trade_caravans`, `trade_contracts`, `trade_days`.

## Правила

- Контракты не меняются.
- `src/main.cpp` — только integrator; `godot/ui/**` — только UI-кодер.
- После обоих: сборка, CTest, Godot headless и smoke панелей.
