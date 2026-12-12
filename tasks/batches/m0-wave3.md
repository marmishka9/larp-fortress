# Батч `m0-wave3`

## Цель

Параллельно закрыть инфраструктуру: CI (T0.7), заглушки модулей с отдельными
целями (T0.9), headless-бенч (T0.10). Ревью и критика T0.6/T0.8 идут
одновременно, read-only.

## Baseline

- Коммит: `bbfa496` (T0.6 + T0.8 verified)
- Снимок: `$TMPDIR/neon-depths-baseline/m0-wave3`
- Маркер: `$TMPDIR/neon-depths-marker-m0-wave3`

## Задачи

| ID | Зона | Агент | Статус |
|---|---|---|---|
| T0.7 | `.github/**` | integrator | done |
| T0.9 | `src/**` (кроме `src/main.cpp`) | integrator | done |
| T0.10 | `tools/bench/**` | perf | done (проверено оркестратором) |
| — | read-only | reviewer | in_progress |
| — | read-only | critic | in_progress |

## Проверки

- [ ] YAML parse `.github/workflows/*.yml`
- [ ] `cmake --preset debug && cmake --build build/debug -j`
- [ ] `cmake --build build/debug --target core data world sim industry save`
- [ ] `cmake --build build/debug --target bench`
- [ ] `./build/debug/bin/bench --scene smoke --ticks 10 --budget-ms 50`
- [ ] Godot headless без ERROR
- [ ] zone-check по отчётам агентов
- [ ] reviewer + critic, замечания закрыты

## Результат

- T0.9: 14 модульных целей + registry, сборка зелёная (проверено агентом до
  рефакторинга core/подкаталогов; пересборка после контрактов v0.1).
- T0.10: `bench` собран и проверен оркестратором: smoke p95=0.0042 мс,
  ecs_1000 p95=0.0114 мс, paths → код 2, JSON/CSV пишутся.
- T0.7: workflow создан, YAML валиден; реальный CI прогон — после пуша/remote.
- reviewer: 3 major (format config, schema validation, godot pin proof) —
  закрываются в m0-wave4.
- critic: контракты v0 нереализуемы → v0.1 (architect A/B).

Заполняется после завершения.
