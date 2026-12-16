# Батч `m46-rework` — закрытие ревью M42–M46

Baseline: `6e584bb` (ветка `main` до батча). HEAD батча: `ee571bf` (после re-review — финальная синхронизация этого файла).

## Цель

Довести до `approve` все открытые `needs work` ревью M42–M46, закрыть
`approve`-задачи действиями, добавить evidence в `tasks/evidence/` и
синхронизировать task yaml, доску и документацию; подготовить спеки M47.

## Задачи

| ID | Зона | Вердикт critic | Отчёт |
|---|---|---|---|
| M42-INT-01 | `src/main.cpp`, `scripts/**` | approve | `tasks/reviews/M42-INT-01.8480ed5.md` |
| M43-BODY-01 | `src/entities/body/**`, `tests/entities/body/**` | approve | `tasks/reviews/M43-BODY-01.77517f2.md` |
| M43-FOOD-03 | `src/sim/food/**`, `tests/sim/food/**` | approve | `tasks/reviews/M43-FOOD-03.b764da7.md` |
| M43-MACHINES-02 | `src/industry/machines/**`, `tests/industry/machines/**` | approve | `tasks/reviews/M43-MACHINES-02.ad90116.md` |
| M43-SCHEDULE-02 | `src/sim/schedule/**`, `tests/sim/schedule/**` | approve | `tasks/reviews/M43-SCHEDULE-02.cbc4928.md` |
| M44-ANIMALS-06 | `src/sim/animals/**`, `tests/sim/animals/**` | approve | `tasks/reviews/M44-ANIMALS-06.0bd5c9a.md` |
| M44-CULTURE-03 | `src/sim/culture/**`, `tests/sim/culture/**` | approve | `tasks/reviews/M44-CULTURE-03.6320862.md` |
| M44-DATA-03 | `data/**` | approve | `tasks/reviews/M44-DATA-03.d2219e9.md` |
| M44-JUSTICE-07 | `src/sim/justice/**`, `tests/sim/justice/**` | approve | `tasks/reviews/M44-JUSTICE-07.95bc831.md` |
| M44-MODDING-04 | `tests/modding/**`, `mods/**` | approve | `tasks/reviews/M44-MODDING-04.0127ac5.md` |
| M46-DATA-01 | `data/**`, `locales/**` | approve | `tasks/reviews/M46-DATA-01.f7862a9.md` |
| M46-TESTDATA-01 | `tests/data/validate/**` | approve | `tasks/reviews/M46-TESTDATA-01.6b79680.md` |
| M46-ECON-01 | `src/economy/**`, `tests/economy/**` | approve | `tasks/reviews/M46-ECON-01.e884932.md` |
| M46-FIRE-01 | `src/world/fire/**`, `tests/world/fire/**` | approve | `tasks/reviews/M46-FIRE-01.2522db1.md` |
| M46-MED-01 | `src/entities/medical/**`, `tests/entities/medical/**` | approve | `tasks/reviews/M46-MED-01.3e17995.md` |
| M46-TEST-01 | `tests/{perf,golden,integration}/**`, `tools/scenarios/**` | approve | `tasks/reviews/M46-TEST-01.0b80544.md` |
| M46-UI-01 | `godot/ui/**` | approve | `tasks/reviews/M46-UI-01.d822327.md` |
| M46-WORK-01 | `src/sim/work/**`, `tests/sim/work/**` | approve | `tasks/reviews/M46-WORK-01.2674995.md` |

Общий `reviewer` на батч: `tasks/reviews/batch-m46-rework.reviewer.md` (первый вердикт `blockers` → re-review после исправлений: `approve`).

## Новые файлы

- `godot/ui/selftest_panels.gd` (headless-самопроверка 18 панелей);
- `tools/scenarios/run_scenario.sh` (кросс-процессный golden);
- `scripts/probe_m42_culture.gd` (60000-тиковая проба M42-INT-01);
- `data/recipes/make_turnip_seeds.json`;
- `tasks/M46/testdata_fix.yaml`;
- `docs/design/m47-{player-loop-goals,fire-showcase,balance-food-water,trade-market,health-scars-justice}.md`;
- `tasks/evidence/*.log` (build/test/bench/data/godot).

## Проверки

- `cmake --preset debug && cmake --build build/debug -j` → ok;
- `ctest --test-dir build/debug` → 85/85 passed (последовательно; при `-j 2` возможны флаки перф-бюджетов `items`/`family`);
- `bash tools/scenarios/run_scenario.sh build/debug` → hash совпал;
- `PATH="$TMPDIR/nd-venv/bin:$PATH" ./scripts/validate-data.sh` → `data ok: 339 defs`;
- `python3 scripts/validate-schemas.py` → 19 схем / 339 примеров ok;
- `GODOT_BIN=... godot --headless --path godot -s res://ui/selftest_panels.gd` → `SELFTEST OK: 262 checks`;
- `bash scripts/validate-tasks.sh --strict` → 235 ok;
- полный `scripts/ci.sh` (Debug, scenario, nogodot, schemas, data, tasks, godot, format, clang-tidy, ASan) → rc 0, `tasks/evidence/m46-rework.ci.log` (Debug 85/85 + ASan 85/85).

## Замечания / follow-up

- Решения M47: `docs/design/DECISIONS.md` D-006…D-021 и 5 спек `docs/design/m47-*.md`.
- `M46-MAIN-01` не начат (draft): регенерация жилы, `raid_active_`, мёртвые воркеры, EMA миграции, сохранение/загрузка.
- Follow-up из ревью: интеграция огня/рынка/кражи/шрамов/посещаемости/локализации; save v14+; стоимость обслуживания станков (D-021); восстановление целостности тканей после лечения (M43-BODY-01); ёмкость пастбища (D-001); contract-запросы M43-SCHEDULE-02 (экспорт `assign_shift`/`ActivityQuery`) и M44-MODDING-04 (defs-binding `LuaHost`).
- Флейки перф-бюджетов под параллельным `ctest -j2`: `items`, `family`, `zones_perf` (бюджеты ослаблены ранее/проверяются последовательно).

## Disposition по замечаниям `reviewer`

Вердикт `reviewer`: `blockers` (`tasks/reviews/batch-m46-rework.reviewer.md`). Ниже — что
сделано с каждым пунктом.

| Замечание | Disposition |
|---|---|
| [blocker] у M46-TESTDATA-01 нет своего отчёта critic | Исправлено: отдельный critic написал `tasks/reviews/M46-TESTDATA-01.6b79680.md` (verdict `approve`); `tasks/M46/testdata_fix.yaml` указывает на него; строка батча/доска обновлены. |
| [major] `tasks/batches/m46-rework.md` не в коммите, нет таблицы disposition | Исправлено: файл в коммите, таблица disposition — этот раздел. |
| [major] `docs/STATUS.md` / `README.md` противоречат факту | Исправлено: 18 задач `approve/done`, D-001..D-021 заведены, M47-спеки — черновики с §10, CI-лог `tasks/evidence/m46-rework.ci.log` (rc 0), ретроспективные 81/81 не переписаны. |
| [major] M47-спеки не синхронизированы с D-016 (кражи) | Исправлено designer: health/trade спеки приведены к D-016 (8/50/0.04/14/3, stress≥70, mood tie-break, 0x62000000, ≤3/≤8, 70/35). |
| [major] D-012/баланс против D-019 (floor vs аддитивность) | Исправлено designer: D-019 описывает фактический `FoodStack`/double-остаток, `spoil_amount` — stateless floor; D-012 и спека баланса переведены на аддитивную модель ведер fresh/stored. Шапка `tests/sim/food/test_spoil.cpp` обновлена. |
| [major] неверные D-ссылки в 5 спеках | Исправлено designer: петля D-006..D-009, огонь D-010/D-011, баланс D-012/D-013/D-020/D-021, торговля D-014/D-016, здоровье D-015/D-016, sidecar D-017; стоимость обслуживания — D-021. |
| [major] D-020 заявляет нереализованное | Исправлено designer: D-020 разделён на «Реализовано в M42-INT-01» и «Целевое / follow-up M47-MAIN-UPKEEP»; потолки 1000/1e6 и reopen/частичный платёж честно помечены follow-up. |
| [major] атрибуция `scripts/**` и `.gitignore` в коммитах | Принято к сведению письменно: `scripts/**` — общие файлы, правка integrator (AGENTS §2); `.gitignore` был оформлен отдельным коммитом `ff4279c` с evidence-исключением. История не перезаписывается; атрибуция зафиксирована этой таблицей и строкой «Интеграторские файлы» ниже. |
| [major] follow-up из approve-ревью потеряны | Исправлено: заведены 10 draft-задач `tasks/M47/*.yaml` с `caused_by` (M47-MED-FOLLOWUP, M47-ECON-LATE, M47-DATA-FOLLOWUP, M47-MAIN-UPKEEP, M47-UI-FOLLOWUP, M47-WORK-FOLLOWUP, M47-CULTURE-FOLLOWUP, M47-JUSTICE-FOLLOWUP, M47-SCHEDULE-CONTRACT, M47-MODDING-CONTRACT) — `validate-tasks --strict` → 235 ok. |
| [major] M42-INT-01 проба без deaths/migrants/raids/sc_tamed, нет zone/data логов | Принято как follow-up `M47-MAIN-UPKEEP` (полные колонки пробы, лог без grep-фильтра, integration-тесты upkeep, UI-строки, решение D-020). Код M42-INT-01 и его evidence (build/test/bench) в коммите `8480ed5`. |
| [minor] формулировки acceptance M43/M42, дубли evidence DATA, `state: draft` у M46-MAIN-01 | Исправлено в task yaml. |
| [minor] evidence названы `.worktree.`/`.fix.`; M46-MED build «no work to do»; ECON test-log обновлён под именем worktree | Принято: логи сняты на текущем содержимом (worktree/fix) с реальным rc; sha и отчёты critic привязаны в yaml. Пересъёмка с именем `<sha>` — косметика (M47-MED-FOLLOWUP). |
| [minor] STATUS исторический 81/81, `M47` «не нарезаны» | Исправлено в docs/STATUS.md. |
| [minor] нет ci-лога в evidence | Исправлено: `tasks/evidence/m46-rework.ci.log` (`bash scripts/ci.sh`, rc 0, Debug 85/85 + ASan 85/85, scenario/nogodot/schemas/data/tasks/godot/format ok). |

### Интеграторские файлы в батче

- `scripts/ci.sh`, `scripts/validate-data.sh`, `scripts/probe_m42_culture.gd` — зона
  интегратора (`M42-INT-01`, коммит `8480ed5`), добавлены `scenario` и UI-selftest в CI,
  правило `tag:wild`/`tag:farm` для растений.
- `.gitignore` — exception `!tasks/evidence/*.log` (коммит `ff4279c`), чтобы evidence
  попадал в репозиторий.
- `docs/STATUS.md`, `README.md` — синхронизация с фактом батча и M47-спеками.
- `tasks/board.md`, `tasks/batches/m46-rework.md` — зона оркестратора.
- `tests/industry/items/test_items.cpp`, `tests/sim/family/test_family_restore.cpp`,
  `tests/economy/trade/trade_perf.cpp`, `tests/sim/culture/test_culture.cpp` — стабилизация
  перф-бюджетов Debug/ASan для общего CI (флейки на шумных раннерах).
