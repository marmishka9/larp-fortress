# Журнал проверок

Даты — 2026-12-12/13. Команды выполнялись на MacBook Air M5 (10 ядер, 16 ГБ).

## M0 — агентная фабрика

- `cmake --preset debug && cmake --build build/debug -j` — ok.
- `cmake --build build/debug --target contracts` — 14 заголовков, `-Werror`, ok.
- `sizeof(Tile)=16`, `sizeof(ItemStack)=12`, `sizeof(GlyphInstance)=6`.
- `scripts/check-godot.sh` — `NeonDepths ready (GDExtension loaded)`, без ERROR.
- `scripts/validate-data.sh` — 3 дефа, ссылки разрешаются.
- `scripts/validate-schemas.py` — 19 схем draft 2020-12 + примеры, ok.
- `scripts/validate-tasks.sh` — задачи и этапы, ok.
- T0.11: `ctest -R 'contracts|golden_smoke'` — 2/2.

## M1 — ядро

- `core_ecs` — 1000 create/destroy, итерация < 2 мс.
- `core_tasks` — 247 assertions, 12 cases, repeat 10/10.
- `core_time` — 1200 тиков/день, 336 дней/год, 10 лет без потерь.
- `core_rng` — PCG32, 10085 assertions, распределение/хи-квадрат.
- `core_events` — per-thread арены, ASan/TSan ok.
- `core_prof` — p50/p95/p99, бюджеты, CSV/JSON.
- `core_integration` — 1000 сущностей × 1000 тиков, p50/p95/p99, бюджет.
- `core_golden` — один сид = один hash, 1200 тиков = день.
- `tests/tools/core/run_core_smoke.sh` — ok.

## M1.5 — тонкий срез

- `spike --headless --ticks 100 --dig 10,10,10 --frame ... --save ...` — ok.
- `spike --load ... --frame ...` — кадр идентичен.
- `spike_core_tests` — 77 assertions, 5 cases.

## M2 — данные (в работе)

- simdjson v5.4.1 собирается через FetchContent.
- TagTable: 10k тегов, 50074 assertions.
- RegistryStore / Loader / Loc / Content — в работе.

## Как повторить

```bash
bash scripts/configure-task.sh M1-TESTS-01
cmake --build build/tasks/M1-TESTS-01 -j
ctest --test-dir build/tasks/M1-TESTS-01 --output-on-failure
bash scripts/check-godot.sh
python3 scripts/validate-schemas.py
```
