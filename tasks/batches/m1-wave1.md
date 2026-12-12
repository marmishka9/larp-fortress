# Батч `m1-wave-1`

## Цель

Скелет ядра: ECS, пул потоков/граф задач, тик/календарь. Три независимые зоны.

## Baseline

- Коммит: `c5f8255` (contracts v0.2 + T0.11 green)
- Снимок: `$TMPDIR/neon-depths-baseline/m1-wave1`
- Маркер: `$TMPDIR/neon-depths-marker-m1-wave1`

## Задачи

| ID | Зона | Агент | Статус |
|---|---|---|---|
| M1-ECS-01 | `src/core/ecs/**`, `tests/core/ecs/**` | coder | done |
| M1-TASKS-01 | `src/core/tasks/**`, `tests/core/tasks/**` | coder | done |
| M1-TIME-01 | `src/core/time/**`, `tests/core/time/**` | coder | done |
| M1-RNG-01 | `src/core/rng/**`, `tests/core/rng/**` | coder | done |

## Проверки

- [ ] `scripts/configure-task.sh <id>` для каждой
- [ ] сборка `core_ecs`, `core_tasks`, `core_time`
- [ ] `ctest -R core_ecs|core_tasks|core_time`
- [ ] 1000 сущностей < 2 мс
- [ ] пустой тик < 1 мс
- [ ] TSan/ASan смоук
- [ ] zone-check по отчётам

## Результат

Заполняется после завершения.
