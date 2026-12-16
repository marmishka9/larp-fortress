# Батч `m47-wave1` — интеграция M47 (модули, UI, main, CI-перф)

Baseline: `469be58`. HEAD: текущий `main` (см. `git log`).

## Задачи и вердикты

| ID | Зона | Вердикт critic | Отчёт |
|---|---|---|---|
| M47-ARCH-01 | `include/contracts/**`, `docs/CONTRACTS.md`, `docs/adr/**` | approve | `tasks/reviews/M47-ARCH-01.042e7c35.md` |
| M47-FOOD-01 | `src/sim/food/**` | approve | `tasks/reviews/M47-FOOD-01.88e4318.md` |
| M47-ANIMALS-01 | `src/sim/animals/**` | approve | `tasks/reviews/M47-ANIMALS-01.967e7e98.md` |
| M47-FIRE-01 | `src/world/fire/**` | approve | `tasks/reviews/M47-FIRE-01.f7ddea6.md` |
| M47-ECON-TRADE-01 | `src/economy/trade/**` | approve | `tasks/reviews/M47-ECON-TRADE-01.77c94a9.md` |
| M47-ECON-MARKET-01 | `src/economy/market/**` | approve | `tasks/reviews/M47-ECON-MARKET-01.009d431.md` |
| M47-CONTENT-01 | `locales/**` | approve | `tasks/reviews/M47-CONTENT-01.a8c83dde.md` |
| M47-MED-01 | `src/entities/medical/**` | approve | `tasks/reviews/M47-MED-01.ff1cd65.md` |
| M47-BODY-01 | `src/entities/body/**` | approve | `tasks/reviews/M47-BODY-01.8029949.md` |
| M47-LOOP-01 | `src/main.cpp` | approve | `tasks/reviews/M47-LOOP-01.e5961f91.md` |
| M47-MAIN-BALANCE | `src/main.cpp`, `scripts/probe_m47_balance.gd` | approve (условно, D-025) | `tasks/reviews/M47-MAIN-BALANCE.482db48.md` |
| M47-MAIN-WORK | `src/main.cpp` | approve | `tasks/reviews/M47-MAIN-WORK.070b2d10.md` |
| M47-MAIN-UPKEEP | `src/main.cpp`, `scripts/probe_m42_culture.gd` | approve | ожидает critic-отчёт (задача закрыта по build/test/bench) |
| M47-MAIN-FIRE | `src/main.cpp` | needs work | `tasks/reviews/M47-MAIN-FIRE.a16a8e4.md` |
| M47-UI-START-01 | `godot/ui/**` | approve | `tasks/reviews/M47-UI-START-01.d57ee1f.md` |
| M47-UI-HUD-01 | `godot/ui/**` | approve | `tasks/reviews/M47-UI-HUD-01.b302c79.md` |
| M47-UI-PANELS-01 | `godot/ui/**` | approve | `tasks/reviews/M47-UI-PANELS-01.a2cadd7.md` |
| M47-UI-WORKSTATUS | `godot/ui/**` | approve | `tasks/reviews/M47-UI-WORKSTATUS.158061eb.md` |
| M47-CI-PERF | `tests/**`, `docs/PERFORMANCE.md` | needs work | `tasks/reviews/M47-CI-PERF.b2c287a4.md` |

## Проверки

- `bash scripts/ci.sh` → rc 0, `tasks/evidence/m47-wave1.ci.log`
  (Debug 85/85 + ASan 85/85, scenario, nogodot, schemas, data 339 defs,
  tasks, godot selftest 441 checks, format ok).
- `bash scripts/validate-tasks.sh --strict` → 266 ok.
- Headless самопроверки: `selftest_panels.gd` 441 checks, `selftest_hud.gd` 72,
  `selftest_start.gd` 198; `check-godot: ok`.
- 40-суточные пробы: `tasks/evidence/M47-MAIN-BALANCE.worktree.bench.log`
  (59 грядок: day3 pop=19/gate=warmup, day20=22, day40=34, deaths=16,
  starving=0), `.nofarms.log` (day40 pop=9, food=413).

## Открытые действия (до закрытия M47)

- `M47-MAIN-FIRE` (needs work): live-проверка §7.2, round-trip v16, reject,
  v13/v15, байт-детерминизм → `M47-TEST-FIRE`; исправить частичное списание
  воды в designate_rect kind 8 и краевые баги из ревью.
- `M47-CI-PERF` (needs work): полный Debug+ASan ctest-лог, исправить
  комментарии/`docs/PERFORMANCE.md` (D-025+, p95 trade 0.071–0.075) и
  `ci_perf.yaml`.
- `M47-MAIN-BALANCE`: условный approve; `M47-BALANCE-TUNE` (D-025) —
  атрибуция 16 смертей и целевые числа; `M47-TEST-BALANCE` — тесты/перф
  дневной ветви.
- Следующие задачи: `M47-MAIN-HEALTH`, `M47-MAIN-TRADE`, `M47-UI-UPKEEP`,
  `M47-TEST-LOOP-01`, `M47-UI-EXTRA`, `M47-MED-FOLLOWUP`, `M47-DATA-FOLLOWUP`,
  `M47-ECON-EXTRA`, `M47-UI-WORKSTATUS` locales-ключи `ui.jobs.*`.
- `M47-MAIN-UPKEEP`: нужен отдельный critic-отчёт по диффу (сейчас только
  evidence build/test/bench).
