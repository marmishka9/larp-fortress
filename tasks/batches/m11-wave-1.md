# Батч m11-wave-1 — медицина, история, торговля, ML-слой, UI-панели

Дата: 2026-12-13
Baseline: `a8ceab6` (`showcase: live work system — residents dig designated tiles; sidebar jobs; CI green`)
Маркер: `$TMPDIR/neon-depths-marker-m11-wave-1`

## Цель

Пять независимых зон, без изменения контрактов: углубить системы жителей,
мира и экономики, добавить ML-слой с fallback и сделать панели UI, не ломая
текущий showcase.

## Задачи и зоны

| ID | Зона | Контракты | Проверка |
|---|---|---|---|
| M7-MED-01 | `src/entities/medical/**`, `tests/entities/medical/**` | entities/data/core | `ctest -R medical` |
| M8-HIST-01 | `src/worldgen/history/**`, `tests/worldgen/history/**` | worldgen/core | `ctest -R history` |
| M8-TRADE-02 | `src/economy/trade/**`, `tests/economy/trade/**` | economy/core | `ctest -R trade` |
| M10-ML-02 | `src/ml/classify/**`, `tests/ml/classify/**` | ml/core | `ctest -R ml_classify` |
| M8-UI-02 | `godot/ui/**` | ui_bridge | `godot --headless --quit-after 400` |

## Новые файлы

Каждая зона создаёт свои файлы и `CMakeLists.txt` внутри своей зоны.
Никаких правок корневого `CMakeLists.txt`, `include/contracts/**`,
`data/schema/**`, `scripts/**`, `docs/**` не требуется и не разрешено.

## Порядок

1. Baseline-тег, маркер.
2. Пять кодеров одним ходом.
3. После всех: `git status --porcelain -uall`, `find -newer`, диффы по зонам.
4. `integrator`: полная сборка и `scripts/ci.sh`.
5. `reviewer` + `critic` параллельно; замечания — исправить или отклонить письменно.
6. Коммит с id задач, обновление доски.
