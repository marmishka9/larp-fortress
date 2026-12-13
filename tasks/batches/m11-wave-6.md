# Батч m11-wave-6 — фауна, потребности, сортировка, еда

Baseline: `a095fe8`

| ID | Зона |
|---|---|
| M11-INT-05 | `src/main.cpp` |
| M5-NEEDS-02 | `src/sim/needs/**`, `tests/sim/needs/**` |
| M6-BELT-02 | `src/industry/belts/**`, `tests/industry/belts/**` |
| M11-CONTENT-03 | `data/creatures/**`, `data/items/**`, `data/recipes/**`, `locales/**` |

## Результат

- M11-INT-05: 9 животных (4 оленя, 2 кабана, 3 волка), шаг 4 тика,
  волки кусают жителей через Body/Health. Probe 1500 тиков: attacks=45,
  wounded=5, deaths=0; с рейдом 3000 тиков: attacks=90, deaths=1.
  sc_animals/sc_wolves/sc_animal_attacks, глифы a/b/w.
- M5-NEEDS-02: NeedEffects (work_speed 0.2..1.0, mood_delta, blood/consciousness
  loss только 0..10), satisfy_need; 22 теста, 1000 жителей p95 0.067 мс.
- M6-BELT-02: Route с filter_item/tag_mask/priority, add_route и полосы
  приоритета; 20 кейсов, 20k+150 маршрутов p95 0.28–0.32 мс.
- M11-CONTENT-03: elk/lynx/farm_dog, 3 пищевых предмета, 3 рецепта, ru/en;
  282 дефа, схемы 19/282.
- CI 61/61 Debug+ASan.
