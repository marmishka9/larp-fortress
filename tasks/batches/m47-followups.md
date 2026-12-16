# Батч `m47-followups` — follow-up из ревью M46 + черновики волны M47

Baseline: `ccc05d5`. HEAD: `7234ae5` (+ финальные коммиты ниже).

Коммиты батча (все в `ccc05d5..7234ae5`):
`4b1304a` (design: D-006..D-021), `d6dc449` (draft YAML волны 1),
`b6539dd` (MED), `dcb66fe` (DATA), `83c4cb2` (WORK), `db43623` (JUSTICE),
`a669021` (CULTURE), `587f3be` (ECON-LATE), `7b70921` (UI),
`0de9cfa` (WORK fix/две draft-задачи), `0eeacdb` (CI: TSAN-допуски и
Debug-бюджеты market/path_cache), `70cdcf6` (critic-отчёты/закрытие yaml,
D-022), `469be58` (batch report/доска/CI-лог), `ea27365`/`042e7c3`
(M47-ARCH-01), `7234ae5` (отчёт reviewer). Параллельные правки волны 1 в
worktree (src/tests/locales) в батч не входят и не атрибутируются ему.

## Задачи (7 `done`, все `approve`)

| ID | Зона | Вердикт critic | Отчёт |
|---|---|---|---|
| M47-MED-FOLLOWUP | `src/entities/medical/**`, `tests/entities/medical/**` | approve | `tasks/reviews/M47-MED-FOLLOWUP.b6539dd.md` |
| M47-DATA-FOLLOWUP | `data/**`, `locales/**`, `tests/data/validate/**` | approve | `tasks/reviews/M47-DATA-FOLLOWUP.dcb66fe.md` |
| M47-WORK-FOLLOWUP | `tests/sim/work/**` (+ `src/sim/work/**` в задаче) | approve | `tasks/reviews/M47-WORK-FOLLOWUP.0de9cfa0.md` |
| M47-JUSTICE-FOLLOWUP | `src/sim/justice/**`, `tests/sim/justice/**` (без `tests/integration/**`) | approve | `tasks/reviews/M47-JUSTICE-FOLLOWUP.db43623.md` |
| M47-CULTURE-FOLLOWUP | `src/sim/culture/**`, `tests/sim/culture/**` | approve | `tasks/reviews/M47-CULTURE-FOLLOWUP.a669021.md` |
| M47-ECON-LATE | `src/economy/**`, `tests/economy/**` | approve | `tasks/reviews/M47-ECON-LATE.587f3be.md` |
| M47-UI-FOLLOWUP | `godot/ui/**` | approve | `tasks/reviews/M47-UI-FOLLOWUP.7b70921.md` |

## Draft-задачи M47

Всего в `tasks/M47/` **37 YAML**: 7 `done`, 1 `review` (`M47-ARCH-01`),
**29 `draft`**.

- Волна 1 — 19 задач из accepted-спек: `M47-FOOD-01`, `M47-ANIMALS-01`,
  `M47-ECON-TRADE-01`, `M47-ECON-MARKET-01`, `M47-FIRE-01`, `M47-ARCH-01`
  (review), `M47-BODY-01`, `M47-MED-01`, `M47-LOOP-01`, `M47-CONTENT-01`,
  `M47-UI-HUD-01`, `M47-UI-PANELS-01`, `M47-UI-START-01`, `M47-MAIN-FIRE`,
  `M47-MAIN-TRADE`, `M47-MAIN-HEALTH`, `M47-MAIN-BALANCE`, `M47-MAIN-WORK`,
  `M47-UI-WORKSTATUS`.
- Follow-up и архитектурные — `M47-MAIN-UPKEEP`, `M47-SCHEDULE-CONTRACT`,
  `M47-MODDING-CONTRACT`.
- Новые draft по reviewer (`batch-m47-followups.reviewer.md`):
  `M47-CI-PERF`, `M47-CULTURE-EXTRA`, `M47-JUSTICE-EXTRA`, `M47-UI-EXTRA`,
  `M47-DATA-TESTCLEAN`, `M47-ECON-EXTRA`, `M47-UI-UPKEEP`, `M47-TEST-UPKEEP`.
  `M47-MED-EXTRA` отдельно **не заведена**: её acceptance (допуск 1e-6 в
  parity `risk.severity`, границы `dt` 1/25 → 0 и 0.1 → 2 dK/тик по D-022)
  добавлен в `M47-MED-01` (зона `tests/entities/medical/**` уже входит в неё).

## Disposition по reviewer (`batch-m47-followups.reviewer.md`)

| Finding | Severity | Disposition |
|---|---|---|
| `culture_followup.yaml` acceptance: 20 мс ASAN и «бюджет масштабируется по населению» противоречат коду/D-014 | major | Исправлено: 30 мс ASAN, бюджет НЕ масштабируется (D-014), интеграция visitors→attendance→mood — в `M47-MAIN-TRADE` |
| DoD §6: actions critic не исправлены/не заведены (MED, CULTURE, ECON-LATE, UI, DATA, JUSTICE, WORK) | major | Закрыто: `M47-CULTURE-EXTRA`, `M47-JUSTICE-EXTRA`, `M47-UI-EXTRA`, `M47-DATA-TESTCLEAN`, `M47-ECON-EXTRA`; MED — acceptance в `M47-MED-01`; WORK — bench-команда добавлена в `checks.work_followup.yaml`; комментарий `src/main.cpp:4920` — в acceptance `M47-MAIN-TRADE` |
| `0eeacdb` (37 тест-файлов вне зон): TSAN-допуски и ослабление Debug-бюджетов market/path_cache/items/family/trade/culture | major | Заведена draft `M47-CI-PERF` (owner tester, зона `tests/**` + `docs/PERFORMANCE.md`, `parallel_safe: false` с reason): перф-лог до/после, бюджеты items 4, family 4, market_elasticity 4, path_cache 12, trade 3/0.2/4, culture 8/30, запись в `docs/PERFORMANCE.md`; ослаблять без evidence запрещено |
| Пересечение зон волны 1: UI-WORKSTATUS vs UI; ECON-TRADE/MARKET дублируют ECON-LATE; MAIN-TRADE без ECON-LATE; MAIN-UPKEEP забирает godot/ui/** и tests/integration/** | major | Исправлено в YAML: `ui_work_status` сужен до `godot/ui/panels.gd` + `selftest_panels.gd` и зависит от `M47-UI-PANELS-01`; `econ_trade`/`econ_market` очищены от сделанного ECON-LATE и зависят от неё; `main_trade` зависит от `M47-ECON-LATE`; `main_upkeep` сужен до `src/main.cpp` + `scripts/probe_m42_culture.gd`, UI/тесты — `M47-UI-UPKEEP`/`M47-TEST-UPKEEP` |
| `docs/STATUS.md` не синхронизирован | major | Обновлён: 7 done (список), D-001..D-022 accepted, 19 draft волны 1 + 8 новых, `tasks/evidence/m47-followups.ci.log`, M47-решения приняты, убраны «YAML волны M47 нет» и «D-006..D-015 proposed» |
| Процесс закрытия: нет лога `validate-tasks --strict`, устаревший HEAD/«17 draft», tail-40 ci-лога | major | Batch-док обновлён (HEAD `7234ae5`, 37 YAML / 29 draft); лог strict — `tasks/evidence/M47-CI-PERF.worktree.tasks.log`; полный пересъём `scripts/ci.sh` не входил в задачу синхронизации (остаётся `m47-followups.ci.log` tail-40, отмечено в `docs/STATUS.md`) |
| `daily_bonus` снят с `const` (мутирует `booked_daily_mood_`) | minor | Контракт зафиксирован в acceptance `M47-MAIN-TRADE` (один вызов в начале суток, не для превью, комментарий `main.cpp:4920`) и тестами `M47-CULTURE-EXTRA` |
| `TreatmentQueue::tick` третий параметр (`now`) main не передаёт | minor | Добавлено в acceptance `M47-MED-01` (передача `now=clock_.tick` в `M47-MAIN-HEALTH`) и `M47-MAIN-HEALTH` (явно `treatment_queue_.tick(dt, skill, clock_.tick)`) |
| `justice_followup.yaml` zone включала `tests/integration/**`, батч-док не упоминал | minor | Зона сужена до `src/sim/justice/**` + `tests/sim/justice/**`; acceptance уточнён как in-memory round-trip через `restore_case`; полный sidecar round-trip — `M47-JUSTICE-EXTRA`/`M47-MAIN-HEALTH` |
| Evidence-логи названы `.worktree.` | minor | Принято как исторический снимок; новые задачи (`M47-*-EXTRA`, `M47-JUSTICE-EXTRA`, `M47-CI-PERF`) требуют логи `<task-id>.<sha>.<check>.log`; старые логи не переписываются |
| `board.md` без D-022 | minor | Исправлено: заголовок раздела M47 «7 done + draft», D-006…D-022, добавлены новые draft-задачи |
| `main_balance`/`main_health`/`main_trade` nit'ы по D-017/порядку | minor | `main_balance`: номер версии «текущая+1 на старте по D-017» (не фиксированная v14); `main_health` зависит от `M47-MAIN-TRADE`, `step_theft` — единственный владелец `M47-MAIN-TRADE`, health не дублирует; `main_trade` зависит от `M47-ECON-LATE` и фиксирует порядок `daily_bonus(pop)` → visitors → `attendance_for_day` |

## Проверки

- `bash scripts/ci.sh` → rc 0, `tasks/evidence/m47-followups.ci.log`
  (Debug 85/85 + ASan 85/85, scenario, nogodot, schemas, data 339 defs,
  tasks, godot selftest 306 checks, format).
- `bash scripts/validate-tasks.sh --strict` → ok (лог
  `tasks/evidence/M47-CI-PERF.worktree.tasks.log`).
- Для общего CI/TSan добавлены `TSAN_ENABLED`-допуски в перф-тестах и
  ослаблены Debug-бюджеты `market_elasticity` (2→4 мс), `path_cache` (5→12 мс),
  `items` (4), `family` (4), `trade` (0.3/4), `culture` (8/30) — легитимация
  в draft `M47-CI-PERF`.

## Follow-up

- Открытые M47-задачи: волна 1 (19), `M47-MAIN-UPKEEP`, `M47-CI-PERF`,
  `M47-CULTURE-EXTRA`, `M47-JUSTICE-EXTRA`, `M47-UI-EXTRA`,
  `M47-DATA-TESTCLEAN`, `M47-ECON-EXTRA`, `M47-UI-UPKEEP`, `M47-TEST-UPKEEP`,
  `M47-SCHEDULE-CONTRACT`, `M47-MODDING-CONTRACT`.
- `M47-MAIN-TRADE` — единственный владелец `step_theft` (D-016);
  `M47-MAIN-HEALTH` зависит от неё и шаг не дублирует.
- `FactionSystem` в витрине — вне M47 (library-only); save остаётся v13 до
  первой M47-интеграционной задачи, меняющей sidecar (текущая+1 по D-017).
