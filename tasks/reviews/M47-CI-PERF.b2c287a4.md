# Critic report — `M47-CI-PERF`

- task: `M47-CI-PERF`
- commit: `b541f2b..b2c287a4` (ветка от baseline `b541f2b`, коммит `b2c287a M47-CI-PERF: restore trade_perf Debug 0.2, unify sanitizer guards, perf evidence, PERFORMANCE section`; evidence снят с worktree до коммита — см. ниже)
- zone: `["tests/**", "docs/PERFORMANCE.md"]`
- date: `2026-12-17`
- critic: `critic`

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | TSAN/UBSan-допуски приведены к единому паттерну, есть комментарий/раздел PERFORMANCE.md; ни один тест не отключён | выполнено | Все `#if` в `tests/**` теперь `defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)` (grep по `ASAN_ENABLED\|\|TSAN_ENABLED` без UBSan — 0 совпадений; в `tests/core/rng/test_rng_streams.cpp:362` и `tests/core/tasks/test_task_pool.cpp:358` порядок операндов другой, семантика та же). Ни один тест не удалён/не выключен: дифф только меняет ветки порогов. Раздел `docs/PERFORMANCE.md §12` добавлен. |
| 2 | Debug/ASan/TSan бюджеты подтверждены перф-логом до/после и зафиксированы таблицей | частично | Таблица `docs/PERFORMANCE.md:222-230` совпадает с кодом: `items` 4/10 (`test_items.cpp:523-527`), `family` 4/8 (`test_family_restore.cpp:298-304`), `market_elasticity` 4/20 (`test_market_elasticity.cpp:283-291`), `path_cache` 12/100 (`test_path_cache.cpp:413-421`), `trade_perf` 0.2/4 и граф 2/20 (`trade_perf.cpp:49-53,111-119`), `culture` 8/30 (`test_culture.cpp:882-887`). Release-пороги не тронуты (market 1, path_cache 3, trade 0.2). НО: (а) в `acceptance #2` записано «trade Debug 0.3», а код вернул 0.2 — это конфликт внутри yaml, решён в пользу #4/`econ_extra.yaml:20`, требует синхронизации строки acceptance оркестратором; (б) в логах только «после», явного «до»-лога нет (цифры «до» взяты из прежних evidence других задач); (в) `trade_perf.cpp:114-116` врёт: «p95 0.057–0.065 мс», evidence даёт 0.0709–0.0735 (PERFORMANCE.md:228 — 0.070–0.075). |
| 3 | Перф-лог до/после в `tasks/evidence/M47-CI-PERF.*.bench.log`; обоснование ослаблений в PERFORMANCE.md / решении | выполнено | 6 логов `tasks/evidence/M47-CI-PERF.worktree.bench-{items,family,market-elasticity,path-cache,culture,trade-perf}.log`, все `rc: 0`; `trade-perf` — 5 прогонов `ctest --repeat until-fail:5`, p95 0.0709–0.0735, max ≤ 0.1442, budget 0.20. Обоснование — `docs/PERFORMANCE.md §12` + D-023 в `docs/design/DECISIONS.md:264-272`. Замечания: логи называются `.worktree.`, хотя решение `batch-m47-followups` (строка 60) требует для `M47-CI-PERF` формат `<task-id>.<sha>.<check>.log`; замеры сняты с `build/debug` (`CMAKE_BUILD_TYPE=Debug`), а не с `build/tasks/M47-CI-PERF`, как в `checks`. |
| 4 | Коммит `0eeacdb` легитимирован: изменения атрибутированы, полный ctest Debug и ASan зелёные; trade_perf Debug 0.2/0.3 согласован с M47-ECON-EXTRA | частично | Атрибуция и обоснование есть (D-023, PERFORMANCE §12), trade_perf 0.2 согласован с `econ_extra.yaml:20` («либо возвращён 0.2 … либо 0.3 обоснован»). НО «полный ctest Debug и ASan зелёные» ничем не подтверждено: в `tasks/evidence/` нет ни одного лога `M47-CI-PERF` для `checks.build`, `checks.test` (ctest) и ASan-прогона. Есть только 6 bench-логов и `tasks.log` (`validate-tasks --strict`, rc 0, 262 tasks ok). Проверить критерий невозможно. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 3 | Паттерн условий корректен, бюджеты в коде 1:1 с таблицей, Release не тронут, trade Debug честно возвращён к 0.2 (evidence p95 ~0.07). Минусы: неверные цифры в комментарии `trade_perf.cpp:114-116`; в `docs/PERFORMANCE.md:214` осталась ложная оговорка «в части файлов — подмножество без UBSan» (таких файлов после коммита нет); `PERFORMANCE.md:239` пишет «D-024+», хотя D-024 уже занят doc-fix'ом (`D-024` сам требует `D-025+`). |
| tests | 2 | Нет evidence для `checks.build` и `checks.test`; критерий #4 (полный ctest Debug + ASan зелёные) ничем не подтверждён. Bench-логи сняты с ручных бинарников `build/debug/bin/*`, а не командой `checks.bench` (`scripts/bench.sh smoke`). |
| zone | 5 | 14 файлов: `tests/**` (13) + `docs/PERFORMANCE.md`; контракты, схемы, `src/**` не тронуты; всё внутри зоны задачи. |
| need | 4 | Нужная работа: без неё ослабление бюджетов из `0eeacdb` было молчаливым и без evidence, а trade-perf висел с незаконным 0.3. Унификация макросов убирает расхождение веток. |
| loop/balance | 3 | Для геймплея нейтрально (тесты). По балансу перф-контроля: `items/family/market/path_cache` в Debug всё ещё 2x–2.4x от acceptance (4/4/4/12 против 2/2/2/5) — приемлемо как CI-допуск с записью D-023, Release-пороги держат регрессии. |
| ux/clarity | 3 | Таблица §12 читается и полезна, но две фактические неточности (подмножество без UBSan, D-024+) и расхождение цифор в комментарии к `trade_perf.cpp` подрывают доверие к «зафиксированным» числам. |

## code

```text
[blocker] tasks/evidence/ — нет логов для checks.build ("configure-task.sh M47-CI-PERF && cmake --build build/tasks/M47-CI-PERF -j 2"), checks.test ("ctest --test-dir build/tasks/M47-CI-PERF --output-on-failure") и главного из acceptance #4 — полного ctest Debug и ASan зелёных. В evidence только 6 bench-логов и tasks.log. Ситуация: через месяц регрессия в tests/ или падение ASan нельзя отличить от baseline, а DoD §6 ("evidence проверок лежит в tasks/evidence/") формально не выполнен. Исправить: прогнать сборку/ctest Debug и ASan-конфигурацию и положить логи rc+tail.
[major] tests/economy/trade/trade_perf.cpp:114-116 — комментарий утверждает "повторные прогоны Debug дают p95 0.057–0.065 мс", а evidence в этом же коммите (bench-trade-perf.log: p95 0.0709/0.0710/0.0710/0.0708/0.0735) и PERFORMANCE.md:228 дают 0.070–0.075 мс; расхождение в ~20% вводит в заблуждение при следующем пересмотре порога ("запас > 2x" для 0.075 vs 0.2 — на самом деле 2.6x, ок, но цифра-основание неверна). Исправить: "p95 0.071–0.075 мс (max ≤ 0.145 мс)" по факту лога.
[major] tasks/evidence/M47-CI-PERF.worktree.* — имена не по правилу батча (<task-id>.<sha>.<check>.log, см. tasks/reviews/batch-m47-followups.reviewer.md:60, где M47-CI-PERF прямо назван среди новых задач с обязательным sha) и сняты не с build/tasks/M47-CI-PERF, а с build/debug/bin/*; check `checks.bench` — scripts/bench.sh smoke, а в логах прямой запуск бинарников. При расхождении биндаря с зоной задачи evidence не воспроизводится командой из yaml.
[minor] docs/PERFORMANCE.md:214 — оговорка "(в части файлов — эквивалентное подмножество без UBSan)" после коммита неверна: grep по tests/** не находит ни одного `defined(ASAN_ENABLED) || defined(TSAN_ENABLED)`; либо удалить оговорку, либо перечислить `test_rng_streams.cpp:362`, `test_task_pool.cpp:358` как переставленный порядок операндов (семантика идентична).
[minor] docs/PERFORMANCE.md:239 — "только новой записью решения D-024+" конфликтует с существующей D-024 (doc-fix, DECISIONS.md:281 прямо пишет "D-025+"); заменить на D-025+, иначе следующая запись про ослабление бюджета получит номер-дубль.
[minor] tasks/M47/ci_perf.yaml:19 — acceptance #2 требует "trade 0.2 acceptance / Debug 0.3 / 4 sanitizer", а коммит (правильно, по #4 и econ_extra.yaml:20) вернул Debug 0.2; строку acceptance нужно привести к 0.2, иначе формальная сверка yaml vs код всегда будет расходиться (зона оркестратора, не кодера).
[minor] Комментарий tests/sim/family/test_family_restore.cpp:296-297 говорит "в обычной Debug-сборке держим 2 мс (на разгруженной машине ~1.1 мс)", а строка 301-303 ставит 4 мс и говорит про 2.5 мс; комментарий про 2 мс устарел — путает, где acceptance, а где допуск.
зона: ok (tests/** + docs/PERFORMANCE.md, контракты/схемы/src не тронуты)
тесты: не хватает логов полного ctest Debug, ASan-сборки/тестов и сборки целевой зоны; сами перф-проверки зелёные по evidence
риски: (1) UBSAN_ENABLED теперь расширяет ветку ослабленных порогов в CI-пресете, где он уже вместе с -DASAN_ENABLED (CMakePresets.json:47), т.е. поведение CI не меняется, но отдельный UBSan-only прогон тоже уйдёт в ослабленные пороги — это намеренно, зафиксировано в §12; (2) при параллельной правке соседних тестов (tests/**) зона пересекается — задача выполняется вне батча с parallel_safe:false, конфликт маловероятен, но evidence надо обновлять после следующего изменения бюджета; (3) расхождение комментария и evidence повышает шанс следующего "тихого" ослабления порога.
```

## design

```text
[minor] Игроку фича не видна: это тестовый/CI-контур, но "бюджет" — часть контракта производительности игры (1000 жителей/20k предметов на слабом CPU). Ослабление Debug-порогов до 2x–2.4x от acceptance в D-023 создаёт риск, что реальная регрессия 1.5x в Debug пройдёт незамеченной до Release; митигация — Release-пороги не менялись (2/1/3/0.2) и они должны оставаться точкой правды; в §12 это стоит прямо повторить ("регрессию ловит Release-бюджет"), иначе через полгода кто-то ослабит и Release.
нужность: высокая
игровой цикл: не игровая механика; обеспечивает честность CI-проверок перф-бюджетов, которые защищают цикл «исследуй → добуй → построй → защити» от тормозов на 1000 жителей и больших картах
баланс: acceptance не изменён (2/2/2/5/0.2/8), изменены только CI-допуски; trade_perf возвращён к 0.2 — единая точка правды; три-сторонний паттерн гарантирует одинаковое ослабление под ASan/UBSan/TSan
фан: не применимо (нет игровых решений)
упростить: вынести повторяющийся `#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)` в общий заголовок тестов (например, `tests/support/sanitizer_guard.hpp` с макросом `ND_SANITIZER_BUILD`) — одна правка вместо 43 файлов, исчезнет расхождение порядка операндов в rng_streams/task_pool
выбросить: ничего; ручные пороги per-test остаются ( единый коэффициент скрыл бы реальные различия тестов)
```

## verdict

`needs work`

## actions

1. Добавить в `tasks/evidence/` логи для `checks.build` и `checks.test` (сборка `build/tasks/M47-CI-PERF`, `ctest --test-dir build/tasks/M47-CI-PERF --output-on-failure`), плюс логи полного `ctest` Debug и полного `ctest` ASan-конфигурации с `rc` и хвостом — без них acceptance #4 («полный ctest Debug и ASan зелёные») не подтверждён; имена по правилу `<task-id>.<sha>.<check>.log` (минимум `M47-CI-PERF.b2c287a4.test.log`, `...build.log`, `...asan.log`).
2. Исправить комментарий `tests/economy/trade/trade_perf.cpp:114-116` на фактические числа из evidence: «повторные прогоны Debug дают p95 0.071–0.075 мс (max ≤ 0.145 мс)» (вместо 0.057–0.065), и устаревший комментарий `tests/sim/family/test_family_restore.cpp:296-297` («держим 2 мс» → «Debug-допуск 4 мс, acceptance 2 мс»), затем приложить evidence `ctest -R trade_perf --repeat until-fail:5` после правки (комментарий не меняет бинарь, но лог привязать к финальному sha).
3. Поправить `docs/PERFORMANCE.md §12`: убрать «(в части файлов — эквивалентное подмножество без UBSan)» (проверено: все 43 файла используют трёхсторонний паттерн; в двух — тот же набор в другом порядке) и заменить «D-024+» на «D-025+» (D-024 уже занят doc-fix'ом, DECISIONS.md:281); заодно оркестратору привести `tasks/M47/ci_perf.yaml:19` «Debug 0.3» → «Debug 0.2» в соответствии с #4 и `econ_extra.yaml:20`.

## evidence

- `tasks/evidence/M47-CI-PERF.worktree.tasks.log` — `bash scripts/validate-tasks.sh --strict`, `rc: 0`, `tasks ok: 262 (strict)`; взят из evidence, заново не запускал (shell в этом запуске ограничен).
- `tasks/evidence/M47-CI-PERF.worktree.bench-trade-perf.log` — 5 прогонов `trade_perf`, `rc: 0`, p95 0.0709/0.0710/0.0709/0.0708/0.0710, max 0.0950–0.1442, budget 0.20; graph p95 0.0633–0.0663, budget 2.00 — основание для возврата Debug-порога 0.2 и источник расхождения с комментарием `trade_perf.cpp:114-116`.
- `tasks/evidence/M47-CI-PERF.worktree.bench-items.log` — `rc: 0`, `best_ms 1.883 < 4.0` (Debug-ветка).
- `tasks/evidence/M47-CI-PERF.worktree.bench-family.log` — `rc: 0`, restore 2.280 мс (Debug-порог 4), perf 0.047 мс/день.
- `tasks/evidence/M47-CI-PERF.worktree.bench-market-elasticity.log` — `rc: 0`, 1.783 мс (Debug-порог 4).
- `tasks/evidence/M47-CI-PERF.worktree.bench-path-cache.log` — `rc: 0`, 3.516 мс (Debug-порог 12).
- `tasks/evidence/M47-CI-PERF.worktree.bench-culture.log` — `rc: 0`, 4.5503 мс (Debug-порог 8).
- Сборку/тесты/ASan не перезапускал: в доступных инструментах этого запуска shell ограничен, а логов этих проверок в `tasks/evidence/` нет (и именно их отсутствие — blocker).
- Прочитано: `tasks/M47/ci_perf.yaml`, `docs/PERFORMANCE.md:203-242` (§12), `docs/design/DECISIONS.md:264-282` (D-023/D-024), `tasks/reviews/batch-m47-followups.reviewer.md:53-60`, `tasks/M47/econ_extra.yaml:20`, `CMakePresets.json:47`, `.github/workflows/ci.yml:466`, дифф `b541f2b..b2c287a4` (14 файлов, все в зоне).
