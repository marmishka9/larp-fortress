# tools/bench — headless-бенчмарк

Каркас задачи T0.10. Зона: `tools/bench/**` (perf, AGENTS.md §2).
Собирается как цель `bench`, GDExtension и godot-cpp не нужны — только std.

## Сборка и запуск

```bash
cmake --preset debug
cmake --build build/debug --target bench

./build/debug/bin/bench --scene smoke --ticks 10 --budget-ms 50
./build/debug/bin/bench --scene ecs_1000 --ticks 10
./build/debug/bin/bench --scene paths --ticks 1     # код 2: заглушка
```

## CLI

```text
bench --scene <name> --ticks N [--budget-ms X] [--workers N]
      [--warmup N] [--out-dir DIR]
```

| Опция | Смысл |
|---|---|
| `--scene` | сцена (обязательно) |
| `--ticks` | число измеряемых тиков, `>= 1` (обязательно) |
| `--budget-ms` | бюджет p95 в мс; при превышении — код 1 |
| `--workers` | потоки для сцен с параллельным тиком (по умолчанию 1) |
| `--warmup` | прогревочные тики, не попадают в статистику (по умолчанию 0) |
| `--out-dir` | каталог результатов (по умолчанию `<repo>/bench/results`) |
| `-h`, `--help` | справка |

Опции принимаются и как `--ticks 10`, и как `--ticks=10`.

## Сцены

| Сцена | Статус | Что делает |
|---|---|---|
| `smoke` | работает | 1000 dummy-сущностей, интеграция позиций (`dt = 0.05 с`) |
| `ecs_1000` | работает | итерация 1000 элементов ECS-подобного массива |
| `paths` | заглушка | печатает `not implemented`, код 2, метрик не пишет |
| `fluids` | заглушка | печатает `not implemented`, код 2, метрик не пишет |

`paths` и `fluids` намеренно не выдают фиктивных чисел: сцена появляется
только вместе с реальной реализацией (docs/PERFORMANCE.md §6).

`--workers` создаёт пул потоков один раз (в конструкторе сцены); стоимость
`thread spawn` в тик не попадает. `ecs_1000` однопоточная намеренно —
измеряется чистый обход; в отчёте для неё `threads_used = 1`.

## Метрики

- `tick_ms`: p50 / p95 / p99 (nearest-rank), min / max / mean / stdev / total;
- `cpu`: секунды процесса (`getrusage` / `GetProcessTimes`), мс на тик,
  процент одного ядра по настенному времени;
- `memory`: RSS (текущий) и peak RSS (`ru_maxrss` / `GetProcessMemoryInfo`);
- `checksum`: контрольная сумма данных сцены (не даёт выбросить работу тика).

RSS сэмплируется после остановки таймера тика, поэтому не искажает p50/p95.
Время тика — настенное (`std::chrono::steady_clock`).

## Выход

`<out-dir>/<timestamp>/`, где `<timestamp>` — локальное `YYYYMMDDTHHMMSS`
(при совпадении добавляется `-1`, `-2`, ...):

- `result.json` — сцена, конфиг, метрики, бюджет, пути к файлам;
- `ticks.csv` — по строке на тик (имена колонок совместимы с
  `scripts/bench-compare.sh`):

  ```csv
  index,tick_ms,rss_bytes
  0,0.012345,123456789
  ```

## Коды возврата

| Код | Значение |
|---|---|
| 0 | успех |
| 1 | превышен бюджет p95 (`--budget-ms`) |
| 2 | сцена ещё не реализована |
| 3 | ошибка записи результатов |
| 64 | ошибка аргументов |

## Дальше

Следующие сцены (`paths`, `fluids`, `bench_1000`) добавляются в `main.cpp`
вместе с реальной нагрузкой; для них уже есть слоты в реестре `kScenes`.
