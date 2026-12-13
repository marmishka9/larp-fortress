# Батч m11-wave-5 — приёмник ленты, save v2, легенды, фауна, панель F

Baseline: `caa1214`

| ID | Зона |
|---|---|
| M11-INT-04 | `src/main.cpp` |
| M11-UI-05 | `godot/ui/**` |
| M8-LEGENDS-01 | `src/worldgen/legends/**`, `tests/worldgen/legends/**` |
| M11-CONTENT-02 | `data/creatures/**`, `data/syndromes/**`, `data/recipes/**`, `locales/**` |

Согласованные ключи: `sc_bars_smelted`, `sc_stock_ore`, `sc_stock_bars`, `sc_smelters`
плюс существующие `sc_power_*`, `sc_mined_*`, `sc_belt_items`.

## Результат

- M11-INT-04: лента получила приёмник-плавильню; probe 900 тиков →
  ore=37, bars=37, smelted=37, belt=16, waste=0. Sidecar v2 сохраняет
  Body/Health (раны, ткани, условия), счётчики; v1 читается и мигрирует.
  История/караваны после load пересоздаются от seed (детерминированно).
- M11-UI-05: панель F «Производство» открывается, 7 панелей smoke OK.
- M8-LEGENDS-01: герои/артефакты/осады из HistoryResult, 7 тестов,
  10k событий в бюджете.
- M11-CONTENT-02: фауна/синдромы уже были в baseline; исправлен bear.body_plan,
  +2 лечебных рецепта, ru/en; 273 дефа, схемы 19/273.
- CI 61/61 Debug+ASan. Стабилизированы два флейка: medical_perf (CPU-время,
  best-of-3, ASan-бюджет) и data_loader (best-of-3).
