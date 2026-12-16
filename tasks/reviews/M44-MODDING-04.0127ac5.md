# Critic report — `M44-MODDING-04`

- task: `M44-MODDING-04`
- commit: `95bc831..0127ac5` (дифф — `git show 0127ac5`, 6 файлов)
- zone: `src/modding/**`, `mods/**`, `tests/modding/**`
- date: `2026-12-16`
- critic: `critic`

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | `scripts.init` либо реализован (путь внутри мода, ошибка при выходе), либо удалён из manifest/README/init.lua | выполнено | Не регрессировано: `mods/example_events/mod.json` и `mods/example_crops/mod.json` без поля `scripts`; README обоих примеров описывают соглашение `scripts/init.lua` (хост грузит явно), `grep` по `scripts.init` пуст. |
| 2 | `on_load` example_events проверяет `defs.exists` и падает громко при отсутствии | выполнено | `mods/example_events/scripts/init.lua:25-38` без изменений: `error` при `not defs.available()`, на `item:mod_signal_flare` и `event:mod_signal_flare`. Тест `strict on_load needs defs...` по-прежнему в файле (`test_example_events.cpp:159-176`). |
| 3 | `on_event` печатает событие; тест с `set_def_registry` | выполнено | `init.lua:55-62` печатает `example_events: event <name>`; defs/`set_def_registry`-тесты в `test_example_events.cpp` живы (новый cross-mod тест переписывает копию в temp, репозиторный `mods/` не тронут). |
| 4 | тесты modding 3/3 | выполнено | `tasks/evidence/M44-MODDING-04.worktree.test.log`: rc 0, `start 43 modding_hot_reload / 44 modding_lua / 45 modding_mods` — все `Passed`, 100% tests passed out of 3 (2.23 s). Сборка — `...worktree.build.log`: rc 0, `test_example_events.cpp.o` собран, `modding_tests` слинкован. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | Блокер прошлого ревью закрыт по существу: восстановлен `TEST_CASE("example_events: hot reload of one mod keeps the other alive")` в обе стороны (`test_example_events.cpp:197-281`), `reload_changed()==1` на правку одного мода, `==0` без правок, новый хук срабатывает, старый не виден, `on_tick` соседа жив. README-расхождение `on_tick(dt == nil)` исправлено в обоих примерах и совпадает с `init.lua` (`crops README:68-69`, `events README:79-81`). Минус — проверка «старый хук снят» опирается на `last_error()` и порядок обхода хуков (см. `[minor]`). |
| tests | 4 | Межмодовый инвариант снова покрыт, включая оба направления и отсутствие дублей после reload. Нет явного счётчика срабатываний для «старый снят» и нет теста на повторный `on_load`-строгий пример после reload (не обязательно). |
| zone | 5 | `git show --stat 0127ac5`: `mods/example_{crops,events}/README.md`, `tests/modding/CMakeLists.txt`, `tests/modding/example/test_example_events.cpp`, `tasks/evidence/M44-MODDING-04.worktree.{build,test}.log`. `include/contracts/modding.hpp`, `src/modding/**`, `docs/**` не тронуты. Evidence — разрешённый §2 carve-out. |
| need | 5 | Возврат единственного теста межмодового reload — прямое восстановление защиты от регрессии «reload одного мода снимает хуки всех». Документация `on_tick(dt == nil)` убирает ловушку при копировании примера. |
| loop/balance | 3 | На петлю explore→gather→build→defend не влияет; оценка нейтральная по определению. |
| ux/clarity | 5 | README обоих примеров теперь честно разводят режимы: crops — мягкий `defs`, events — строгий `on_load`; `on_tick()` без `dt` описан так же, как исполняется. Комментарий в `tests/modding/CMakeLists.txt:33-34` различает `NEON_MODS_FIXTURES` и `NEON_MODS_FIXTURES_ROOT`. |

## code

```text
[blocker] — нет. Прошлый blocker (удалённый тест
  "example_events: hot reload of one mod keeps the other alive") закрыт:
  тест восстановлен в tests/modding/example/test_example_events.cpp:197-281,
  собирается (evidence build) и проходит в 3/3 (evidence test).

[major] process/tracking — action 3 прошлого ревью выполнен лишь наполовину.
  README теперь явно декларируют порядок set_def_registry → load_mod
  (mods/example_events/README.md:56-70, mods/example_crops/README.md:49-59),
  но read-only defs-binding по-прежнему отсутствует в контракте LuaHost
  (include/contracts/modding.hpp:41-48; docs/CONTRACTS.md §13, строки
  1066-1072, 1120-1122), и нигде не зафиксирован как отдельная задача /
  contract_request / запись в tasks/board.md или docs/design/DECISIONS.md:
  grep по репозиторию не находит ни одного follow-up упоминания.
  Сценарий поломки: модуль, подключающий только include/contracts/modding.hpp
  (AGENTS.md §2), не может вызвать set_def_registry(), а строгий on_load
  example_events возвращает false — пример остаётся неиспользуемым через
  LuaHost*. Это не правка этой зоны и не блокер данного коммита, но оркестратор
  обязан завести отдельную задачу архитектору до закрытия (см. action 1).

[minor] process/evidence — files названы .worktree.*, хотя закоммичены в
  том же коммите 0127ac5 (evidence README §Имя файла допускает worktree для
  незакоммиченных правок; для следующего прогона — .<short-sha>).
  command в build-логе — без "bash scripts/configure-task.sh M44-MODDING-04 &&"
  из checks.build, но добавляет modding_lua_tests/modding_mods_tests; это
  надмножество целей, rc 0, так что доказательство валидно. В test-логе только
  ctest-сводка без числа assertions/cases: запуск нового TEST_CASE виден лишь
  косвенно (он собран в бинарь modding_tests и ctest зелёный).
  Поля evidence:/critic.report/state в tasks/M44/modding_scripts_fix.yaml
  всё ещё не заполнены (файл — зона интегратора, не кодера): после approve
  integrator обязан их добавить и прогнать validate-tasks.sh --strict.

[minor] tests/modding/example/test_example_events.cpp:241-248 — проверка
  «старый on_tick example_events снят» смотрит только константу last_error()
  после call_hook("on_tick", "bad"). Если гипотетический рефакторинг изменит
  порядок обхода хуков так, что crops вызовется после events, ошибка crops
  перетрёт ошибку events и тест ложно пройдёт (events-хук всё ещё висит).
  Сейчас нагрузка на инвариант держится на порядке регистрации. Надёжнее
  проверять отсутствие сообщения events по отсутствию/строке print или
  зарегистрировать в новом чанке только on_event и сравнивать вывод, либо
  вызывать on_tick с dt, который events ловил бы ошибкой, а crops принимает.
  Не блокер: существующий тест проходит и регрессию из прошлого ревью ловит.

[minor] tests/modding/example/test_example_events.cpp:103-110 — bump_mtime
  ставит mtime в будущее (+2 с). Для одного reload на файл это безопасно, но
  при повторном write_file в том же тесте mtime откатается назад; если
  хост когда-нибудь начнёт сравнивать mtime строгим ">" вместо "!=", тест
  станет флейким. Достаточно sleep/утроить шаг или сохранять max(now, old+2s).

зона: ok — только mods/**, tests/modding/**, tasks/evidence/**; контракт и
  src/modding/** не тронуты.
тесты: 3/3 зелёные, межмодовый reload в обе стороны восстановлен; см. minor
  про косвенную проверку снятого хука.
риски: defs-binding в LuaHost не заведён как follow-up — следующий человек,
  загружающий example_events через LuaHost*, снова получит false; если
  оркестратор не заведёт задачу, риск тихо вернётся.
```

## design

```text
[minor] Строгий on_load + README-декларация порядка — правильный сигнал и
  понятная инструкция для моддера, но порядок «сначала defs, потом load_mod»
  всё ещё не выражен в типе LuaHost. Для копирующего пример это ещё один
  неочевидный шаг. Альтернатива прежняя: контрактный read-only defs-binding
  (set_registry_view) отдельной задачей архитектора; до неё README — приемлемая
  мера.

нуженность: высокая для modding-API — восстановлен единственный тест, который
  защищает многомодовою изоляцию хуков при hot reload; README закрывает
  расхождение, которое копировали бы моддеры.
игровой цикл: вне explore→gather→build→defend; усиливает слой «моды
  перезагружаются предсказуемо и не гасят соседей», ничего не дублирует.
баланс: не применимо (нет игровых чисел/ресурсов).
фан: решений игрока нет; выигрыш — меньше скрытых поломок модов при reload.
упростить: нечего — коммит маленький (99 строк теста + 2 абзаца README).
выбросить/отложить: нечего. Контрактный defs-binding — отдельная задача
  архитектора, не расширять эту зону.
```

## verdict

`approve`

Блокер прошлого ревью закрыт: межмодовый hot reload восстановлен в обе стороны, 3/3 теста зелёные, evidence real rc 0, зона и контракты не нарушены, README исправлены. Открытые `[major]`/`[minor]` — за оркестратором/интегратором: завести контрактный defs-binding как отдельную задачу (README-декларация не заменяет контракт) и заполнить поля `evidence:`/`critic.report`/`critic.verdict`/`state` в task yaml.

## actions

1. Оркестратору: завести отдельную задачу / `contract_request` архитектору на read-only defs-binding (`set_registry_view`) в `LuaHost` и явный порядок `set_def_registry` → `load_mod` в `include/contracts/modding.hpp` и `docs/CONTRACTS.md` §13; зафиксировать ссылку в `tasks/board.md` или `docs/design/DECISIONS.md`, чтобы action 3 прошлого ревью не потерялся.
2. Интегратору: в `tasks/M44/modding_scripts_fix.yaml` добавить `evidence: [tasks/evidence/M44-MODDING-04.worktree.build.log, tasks/evidence/M44-MODDING-04.worktree.test.log]`, `critic.report: tasks/reviews/M44-MODDING-04.0127ac5.md`, `critic.verdict: approve`, `state: done` и прогнать `bash scripts/validate-tasks.sh --strict tasks/M44/modding_scripts_fix.yaml`.
3. Кодеру (следующим касанием, не блокер): в `tests/modding/example/test_example_events.cpp:241-248` сделать проверку снятия старого `on_tick` независимой от порядка обхода хуков (например, новый чанк без `on_tick` + вызов `on_tick(0.05)` и проверка, что `last_error()` пуст и старая строка events не печатается), и при следующем прогоне named `0127ac5` приложить `-V` или число assertions/cases в test-лог.

## evidence

- `tasks/evidence/M44-MODDING-04.worktree.build.log` — rc 0, `test_example_events.cpp.o` собран, `bin/modding_tests` слинкован; команда — надмножество целей `checks.build` (без `configure-task.sh`).
- `tasks/evidence/M44-MODDING-04.worktree.test.log` — rc 0, `ctest --test-dir build/tasks/M44-MODDING-04 -R modding --output-on-failure`, 3/3 Test Passed (modding_hot_reload 1.11 s, modding_lua, modding_mods), 2.23 s.
- `git show --stat 0127ac5` — 6 файлов: `mods/example_crops/README.md`, `mods/example_events/README.md`, `tests/modding/CMakeLists.txt`, `tests/modding/example/test_example_events.cpp`, два evidence-лога; `include/contracts/modding.hpp` и `src/modding/**` не входят.
- `tests/modding/example/test_example_events.cpp:197-281` — восстановленный `TEST_CASE("example_events: hot reload of one mod keeps the other alive")`: `load_with_base` → `set_def_registry(store.view())` → `load_mod` обоих примеров → правка `example_events` + `bump_mtime` → `CHECK(reload_changed()==1)`, новый `on_event` срабатывает, старый `on_tick` снят, сосед `example_crops` тикает; затем обратное направление (правим `crops`, `events` `on_event` жив).
- `mods/example_events/README.md:79-81`, `mods/example_crops/README.md:65-69` — `on_tick(dt == nil)` описан по коду: events — ранний `return`, crops — тик учитывается; разница строгости `defs` между примерами зафиксирована.
- `include/contracts/modding.hpp:41-48`, `docs/CONTRACTS.md:1066-1072,1120-1122` — `LuaHost` без defs-binding; follow-up нигде не зарегистрирован (grep по `LuaHost`, `contract_request`, `defs-binding`).
- Свой прогон не делал: evidence-логи зелёные (rc 0), сняты на финальном коде коммита 0127ac5 и соответствуют диффу.
