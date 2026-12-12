# Доска задач

Статусы: `draft → ready → in_progress → review → done` / `blocked`.

WIP: один агент — одна задача. Батч — не больше 6 кодеров.

## Этап 0 — Агентная фабрика

| ID | Задача | Статус | Батч | Зона |
|---|---|---|---|---|
| T0.1 | Скелет репозитория и git | done | wave-0 | корень |
| T0.2 | Протокол AGENTS.md | done | wave-1 | `AGENTS.md` |
| T0.3 | Определения агентов | done | wave-1 | `.opencode/agents/**` |
| T0.4 | Схема задач, доска, шаблон | done | wave-1 | `tasks/**` |
| T0.5 | Скрипты разработки | done | wave-1 | `scripts/**` |
| T0.6 | Сборка и hello-world | ready | wave-2 | CMake, `src/main.cpp` |
| T0.7 | CI на трёх ОС | draft | wave-3 | `.github/**` |
| T0.8 | Контракты v0 и схемы | ready | wave-2 | `include/contracts/**`, `data/schema/**` |
| T0.9 | Заглушки и цели | draft | wave-3 | `src/**` |
| T0.10 | Headless-бенч | draft | wave-3 | `tools/bench/**` |
| T0.11 | Тестовый каркас | draft | wave-4 | `tests/**` |
| T0.12 | Dry-run фабрики | draft | wave-5 | `src/dryrun/**` |

## Этапы 1–12

Задачи создаются оркестратором перед этапом, по одной YAML-задаче на файл в
`tasks/M<N>/`. Доска обновляется после каждого батча.
