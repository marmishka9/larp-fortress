# Батч `m47-followups` — follow-up из ревью M46 + черновики волны M47

Baseline: `ccc05d5`. HEAD: `70cdcf6` (+ CI-лог).

## Задачи (все `approve`)

| ID | Зона | Вердикт critic | Отчёт |
|---|---|---|---|
| M47-MED-FOLLOWUP | `src/entities/medical/**`, `tests/entities/medical/**` | approve | `tasks/reviews/M47-MED-FOLLOWUP.b6539dd.md` |
| M47-DATA-FOLLOWUP | `data/**`, `locales/**`, `tests/data/validate/**` | approve | `tasks/reviews/M47-DATA-FOLLOWUP.dcb66fe.md` |
| M47-WORK-FOLLOWUP | `tests/sim/work/**` | approve | `tasks/reviews/M47-WORK-FOLLOWUP.0de9cfa0.md` |
| M47-JUSTICE-FOLLOWUP | `src/sim/justice/**`, `tests/sim/justice/**` | approve | `tasks/reviews/M47-JUSTICE-FOLLOWUP.db43623.md` |
| M47-CULTURE-FOLLOWUP | `src/sim/culture/**`, `tests/sim/culture/**` | approve | `tasks/reviews/M47-CULTURE-FOLLOWUP.a669021.md` |
| M47-ECON-LATE | `src/economy/**`, `tests/economy/**` | approve | `tasks/reviews/M47-ECON-LATE.587f3be.md` |
| M47-UI-FOLLOWUP | `godot/ui/**` | approve | `tasks/reviews/M47-UI-FOLLOWUP.7b70921.md` |

Дополнительно: design accepted (D-006…D-022, 5 спек M47); интегратор нарезал
17 draft-задач волны 1 (`tasks/M47/*.yaml`, `validate-tasks --strict` → 254 ok);
`M47-MAIN-WORK`/`M47-UI-WORKSTATUS` заведены по требованию critic
M47-WORK-FOLLOWUP.

## Проверки

- `bash scripts/ci.sh` → rc 0, `tasks/evidence/m47-followups.ci.log`
  (Debug 85/85 + ASan 85/85, scenario, nogodot, schemas, data 339 defs,
  tasks, godot selftest 306 checks, format).
- `bash scripts/validate-tasks.sh --strict` → 254 ok.
- Для общего CI/TSan добавлены `TSAN_ENABLED`-допуски в перф-тестах и
  ослаблены Debug-бюджеты `market_elasticity` (2→4 мс) и `path_cache` (5→12 мс).

## Follow-up

- `M47-MAIN-WORK`, `M47-UI-WORKSTATUS`, `M47-MAIN-UPKEEP`, `M47-SCHEDULE-CONTRACT`,
  `M47-MODDING-CONTRACT` и 17 задач волны 1 (`M47-FOOD-01`, `M47-ANIMALS-01`,
  `M47-ECON-TRADE-01`, `M47-ECON-MARKET-01`, `M47-FIRE-01`, `M47-ARCH-01`,
  `M47-BODY-01`, `M47-MED-01`, `M47-LOOP-01`, `M47-CONTENT-01`, UI и MAIN-*).
- Minor из ревью M47-UI/DATA/CULTURE/MED/ECON — в задачах волны 1 и
  `M47-*-FOLLOWUP` (см. отчёты critic).
