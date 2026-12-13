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

## Результат

Все пять задач закрыты, baseline `a8ceab6` → коммит батча.

| ID | Итог | Проверки |
|---|---|---|
| M7-MED-01 | триаж/бинт/давление/жгут/антисептик/операции/заживление; кровопотеря по умолчанию выключена | 9 кейсов, p95 0.327 мс |
| M8-HIST-01 | 30 лет, 5 типов событий; переиспользует faction-id, идемпотентные флаги | 9 кейсов, 0.11 с на 1024² |
| M8-TRADE-02 | полный цикл каравана, delivery только с товаром, грабёж проваливает контракт | 15 кейсов, p95 0.0188 мс/день |
| M10-ML-02 | один запрос в полёте, resync после cancel_stale, cache=false, RU/EN fallback | 12 кейсов |
| M8-UI-02 | U/K/E/?/H панели, Esc, null-check Frame | Godot headless + panel smoke |

CI: 59/59 в Debug и ASan, формат, данные и схемы — зелёные.

## Принятые риски и follow-up

- `medical/history/classify` пока library-only: не подключены к `src/main.cpp`,
  нет сохранения состояния — следующая интеграционная задача.
- Два `DeathCause` (body/medical) и отсутствие контрактных типов
  `HistoryResult`/`Intent` — задача архитектора до интеграции.
- `TradeSystem::events_` не ограничен; вызывающий должен чистить/резервировать.
- UI-панели читают demo `get_status`, а не `ui_bridge::query`/`SimApi`.
