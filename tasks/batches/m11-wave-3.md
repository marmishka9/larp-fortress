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

## Результат

- M11-INT-01: у жителей Body/Health, рейд ранит (R теперь забинжен), медик
  бинтует, смерти считаются; история 256×256/30 лет (14 событий, 6 поселений);
  караваны тикают по дням. Ключи статуса добавлены.
- M11-UI-03: панели V (здоровье) и C (хроника) работают, smoke всех панелей
  прошёл.
- Проверки: CTest 59/59, Godot headless 600 кадров без ошибок, рейд-проб:
  3000 тиков → 2 раненых, 16 перевязок, 1 смерть.
- CI: 59/59 Debug и ASan, формат/данные/схемы зелёные.
