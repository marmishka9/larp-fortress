# Batch review — `m47-followups` (`ccc05d5..469be58`)

- batch: `m47-followups`
- baseline: `ccc05d5`, HEAD: `469be58`
- reviewer: `reviewer`
- date: `2026-12-16`

## Findings (сводка)

```text
[blocker] нет — контракты, схемы и src/save не менялись; HEAD чистый;
  m47-followups.ci.log rc 0 (Debug 85/85 + ASan 85/85); сломанных сборок/API нет.

[major] tasks/M47/culture_followup.yaml:19-20 — acceptance противоречит D-014 и коду:
  «20 мс ASAN» (в тесте 30 мс) и «бюджет масштабируется по населению» (D-014 отклоняет).

[major] DoD §6: часть actions critic не исправлена и не заведена задачами:
  M47-MED (допуск 1e-6 в parity, граничные dt-кейсы, пересъём evidence);
  M47-CULTURE (2 теста после мутаций, комментарий main.cpp:4920);
  M47-ECON-LATE (комментарий trade.hpp:339-340, cap 0.30, тест max_delay=0, trade_perf 0.2);
  M47-UI (_scalar_key не различает типы, selftest invalidate_caches/perf median);
  M47-DATA (скан каталогов/мёртвый if, переименование spring_flood/DECISIONS);
  M47-JUSTICE (static_assert текст, test rename, evidence -R 'justice|sim_integration');
  M47-WORK (bench-команда в checks yaml).

[major] commit 0eeacdb (37 тест-файлов) вне зон задач: TSAN_ENABLED-допуски и
  ослабление Debug-бюджетов market 2→4, path_cache 5→12 (плюс ранее items/family/
  trade/culture) требуют отдельной perf/CI-задачи или записи решения.

[major] Пересечение зон волны 1: M47-UI-WORKSTATUS (godot/ui/**) vs UI-задачи;
  M47-ECON-TRADE/MARKET дублируют сделанное M47-ECON-LATE (delay_caravan, кольцо,
  спред); M47-MAIN-TRADE не зависит от M47-ECON-LATE; M47-MAIN-UPKEEP забирает
  godot/ui/** и tests/integration/** вместе с src/main.cpp.

[major] docs/STATUS.md не синхронизирован (нет 7 done, D-006..D-022 accepted,
  19 draft-задач волны 1, лог m47-followups.ci.log).

[major] Процесс закрытия: нет отдельного лога `validate-tasks --strict`;
  в batch-доке устаревшие HEAD `70cdcf6`/«17 draft»; tail-40 ci-лога не показывает
  все шаги.

[minor] daily_bonus снят const (мутирует booked_daily_mood_); TreatmentQueue::tick
  третий параметр (main не передаёт now); justice_followup.yaml zone включает
  tests/integration (батч-док не упоминает); evidence-логи названы `.worktree.`;
  board :429/:444 без D-022; main_balance/main_health/main_trade nit'ы по D-017/порядку.
```

## Verdict

`needs work` (блокеров в коде/сборке/контрактах нет).

## Actions

1. Исправить acceptance `culture_followup.yaml`/`work_followup.yaml`, переснять
   evidence с точными командами checks и логом `validate-tasks.sh --strict`.
2. Узаконить CI-правки `0eeacdb`: отдельная задача `M47-CI-PERF` (tester/perf) с
   perf-логом и записью решения; не ослаблять бюджеты без evidence.
3. Перекроить волну 1: сузить `M47-UI-WORKSTATUS`/зависимость от UI-PANELS,
   добавить `M47-ECON-LATE` в depends_on `M47-MAIN-TRADE`, убрать дубли
   acceptance из ECON-TRADE/MARKET, разбить `M47-MAIN-UPKEEP`.
4. Для невыполненных actions critic завести draft-задачи либо письменно отклонить
   в `tasks/batches/m47-followups.md`.
5. Обновить `docs/STATUS.md`, `tasks/board.md`, `tasks/batches/m47-followups.md`.
