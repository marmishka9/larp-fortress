# Батч m11-wave-7 — рост колонии, последствия потребностей, медицина

Baseline: `2b7de6d`

| ID | Зона |
|---|---|
| M11-INT-06 | `src/main.cpp` |
| M11-UI-06 | `godot/ui/**` |
| M11-CONTENT-04 | `data/items/**`, `data/recipes/**`, `locales/**` |

Согласованные ключи: `sc_population`, `sc_population_cap`, `sc_migrants`,
`sc_starving`, `sc_dehydrated`, `sc_exhausted` плюс существующие.

## Результат

- M11-INT-06: мигранты 5–10 раз в 600 тиков до cap 1000; каждый получает
  Body/Health/WorkSystem. NeedEffects подключены: флаги + урон blood/consciousness,
  exhausted не двигаются. Probe 5000 тиков: pop=47 migrants=27; 12000 тиков:
  pop=179, starving=123, dehydrated=152, deaths=103. Save/load v2 сохраняет
  население и здоровье.
- M11-UI-06: панель G «Колония», smoke 8 панелей OK.
- M11-CONTENT-04: antipyretic/antirad/oxygen_mask + 3 рецепта, ru/en;
  288 дефов, схемы 19/288.
- CI 61/61 Debug+ASan.
