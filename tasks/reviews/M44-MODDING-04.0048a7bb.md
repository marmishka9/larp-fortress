# Critic report — `M44-MODDING-04`

- task: `M44-MODDING-04`
- commit: `1b7c230..0048a7bb` (дифф — `git diff 1b7c230a 0048a7bb`)
- zone: `src/modding/**`, `mods/**`, `tests/modding/**`
- date: `2026-12-14`
- critic: `critic`

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | `scripts.init` либо реализован (путь внутри мода, ошибка при выходе), либо удалён из manifest/README/init.lua | выполнено | В обоих `mod.json` остались только `id/name/version` (`mods/example_crops/mod.json`, `mods/example_events/mod.json`); `mod_manifest.hpp` поле `scripts` и не читал. `grep` по репо не находит `scripts.init`; README/init.lua переписаны на соглашение `scripts/init.lua` (хост грузит явно). |
| 2 | `on_load` example_events проверяет `defs.exists` и падает громко при отсутствии | выполнено | `mods/example_events/scripts/init.lua:25-38`: `error` при `not defs.available()`, отсутствии `item:mod_signal_flare` / `event:mod_signal_flare`. Тест `example_events: strict on_load needs defs...` проверяет `load_mod == false` без реестра и успех с `set_def_registry`. |
| 3 | `on_event` печатает событие; тест с `set_def_registry` | выполнено | `init.lua:55-62`: `print("example_events: event " .. name)`. Лог прогона содержит `example_events: event event:mod_signal_flare` (см. evidence), т.е. новый чанк реально исполнялся; тест `defs API exposes items and events` вызывает `set_def_registry` и `on_event`. |
| 4 | тесты modding 3/3 | выполнено | `LastTest.log`: `modding_hot_reload` 133 assertions / 12 cases, `modding_lua` 30 / 5, `modding_mods` 113 / 17 — все `Test Passed`, 0.56 s. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | Соглашение и строгий `on_load` реализованы ровно по acceptance; phantom-поле манифеста удалено без побочных эффектов (`src/**` не тронут, loader `scripts` не читал). Минус — примеры разошлись по контракту: `example_crops` `on_load` терпимый, `example_events` строгий, и `on_tick()` без `dt` теперь ведёт себя по-разному. |
| tests | 2 | Новые тесты хороши (fixture `defs_probe`, kind-separation `exists`, строгий `on_load`), но удалён единственный тест, где в один `LuaModHost` загружались **два** мода и перезагружался один при живом соседе. Теперь нет ни одного теста на межмодовую изоляцию хуков при reload (см. blocker). |
| zone | 5 | `git diff --stat` — только `mods/**` и `tests/modding/**`; `include/contracts/modding.hpp` не тронут, `src/modding/**` не тронут. |
| need | 4 | Убирает ложное обещание манифеста (`scripts.init` никогда не читался) и фиксирует одно соглашение — это прямо снижает трение для моддеров. Разработческое, не игровое. |
| loop/balance | 3 | На петлю explore→gather→build→defend не влияет; баланс нейтрален. Оценка нейтральная по определению. |
| ux/clarity | 4 | Документация стала однозначной (путь задаёт хост, порядок `set_def_registry` → `load_mod`). Минус — два примера с противоположной строгостью и расхождение README/`on_tick` про «считает тики». |

## code

```text
[blocker] tests/modding/example/test_example_events.cpp — удалён тест
  "example_events: hot reload of one mod keeps the other alive", а не
  адаптирован. Это был единственный тест, где в один LuaModHost загружались два
  мода и reload_changed() перезагружал один, проверяя, что хуки соседа живы.
  Все оставшиеся reload-тесты грузят ровно один мод:
  test_example_mod.cpp:154 (example_crops), hot_reload/test_hot_reload.cpp:109,
  148, 191, 248, 320, 339. Сценарий поломки: регрессия в
  Impl::unregister_hooks/mod_index (lua_mod_host.cpp:487-502) снимала бы хуки
  всех модов — ни один текущий тест этого не поймает; в игре перезагрузка
  одного мода молча отключит остальные. Плюс это попадает под AGENTS.md §9
  «удалять тесты, чтобы стало зелёным»: после строгого on_load старый тест
  падал бы (load_mod без set_def_registry). Починить, а не удалять: собрать
  store через load_with_base(base, temp.path, ...), вызвать
  host.set_def_registry(store.view()) до load_mod, загрузить оба примера,
  править init.lua одного, CHECK(reload_changed()==1), проверить новый хук и
  живой on_tick соседа (и обратное направление).

[major] design/contract — строгий on_load примера требует
  LuaModHost::set_def_registry(), но этого метода нет в контракте LuaHost
  (include/contracts/modding.hpp:41-48). Модуль, подключающий только контракт
  (AGENTS.md §2: межмодульные включения через include/contracts/**), не может
  загрузить example_events: load_mod вернёт false. До этого коммита defs API
  было опциональным; теперь пример задаёт обязательный порядок вне контракта.
  Альтернатива: contract_request у архитектора на read-only defs binding
  (set_registry_view) в LuaHost, либо пример не должен жёстко требовать
  defs. Отдельная задача, не для этой зоны.

[major] process — нет `tasks/evidence/M44-MODDING-04.0048a7bb.*.log`, и в
  task yaml отсутствуют поля `evidence`/`state`. DoD (§6) и
  `validate-tasks.sh --strict` требуют непустой список существующих логов при
  `critic.verdict: approve`. Фактические результаты взяты из
  `build/tasks/M44-MODDING-04/Testing/Temporary/LastTest.log`
  (final run 16:34:55, code 16:34:46, commit 16:36:59; 3/3 passed). Важно:
  `LastTestsFailed.log` (mtime 16:34:14) содержит `40:modding_hot_reload` —
  это stale-лог прогона ДО правки тестов; в evidence нужно приложить именно
  final-лог, иначе аудит прочтёт его как падение.

[minor] tests/modding/CMakeLists.txt:36-37 — в одну цель добавлены две похожие
  макрос-константы: `NEON_MODS_FIXTURES` (hot_reload/fixtures) и
  `NEON_MODS_FIXTURES_ROOT` (mods/fixtures). Легко перепутать при чтении.
  Достаточно `NEON_MODS_FIXTURES_ROOT` для probe и явного коммента, что
  `NEON_MODS_FIXTURES` — исторически hot_reload.

[minor] mods/example_events/README.md:76 vs scripts/init.lua:42-48 — README
  говорит «on_tick(dt) — считает тики», а код при `dt == nil` делает `return`
  и тик не считает. `example_crops` при `dt == nil` тик считает
  (init.lua:30-43). Для копирующих пример это скрытая разница; поправить
  формулировку или привести примеры к одному поведению.

зона: ok — только `mods/**` и `tests/modding/**`, `src/modding/**` и контракт
  не тронуты.
тесты: 3/3 ctest-целей зелёные (см. evidence), новые defs-тесты осмысленны; но
  межмодовый reload-инвариант потерян (blocker), и нет теста «строгий on_load
  переживает hot reload с подключённым defs».
риски: строгий on_load без контрактного defs-binding делает пример
  неиспользуемым через `LuaHost*`; межмодовая изоляция хуков при reload без
  теста может тихо сломаться на будущем рефакторе lua_mod_host.cpp.
```

## design

```text
[minor] Строгий on_load — правильный сигнал («мод не работает впустую»), но
  порядок set_def_registry → load_mod теперь обязателен и не выражен в
  контракте. Для моддера это ещё один неочевидный шаг, который нельзя вывести
  из типа LuaHost. Смягчение: либо контрактный defs-binding, либо явный
  startup-check в хосте, который сам говорит «реестр не подключён».

[minor] Два примера учат разному: example_crops — «defs опционален», example_events
  — «defs обязателен». Это нормально как два режима, но в README не сказано,
  зачем разница. Одна строка «crops показывает необязательный defs, events —
  строгую проверку» снимет вопрос.

нужность: высокая для modding-API — удалено phantom-поле манифеста, которое
  обещало загрузку, которой не было; это реально экономит время моддерам.
  Для игрока/петли — нулевая, это инструментарий.
игровой цикл: шаг не входит в explore→gather→build→defend; усиливает слой
  «моды расширяют игру предсказуемо», ничего не дублирует.
баланс: не применимо (нет игровых чисел/ресурсов).
фан: решений игрока в коммите нет; выигрыш — меньше «мод молча не работает».
упростить: один fixture-макрос вместо двух; одно поведение `on_tick()` без dt
  в обоих примерах.
выбросить/отложить: нечего; фича маленькая и нужная. Контрактный defs-binding —
  отдельная задача архитектора, не расширять эту зону.
```

## verdict

`needs work`

Блокер один: удалён (а не адаптирован) единственный тест межмодовой изоляции
хуков при hot reload — это регрессия покрытия и нарушение AGENTS.md §9.
Соглашение `scripts/init.lua`, строгий `on_load`, fixture и документация —
сделаны корректно; после восстановления теста и evidence задача закрываема.

## actions

1. Восстановить в `tests/modding/example/test_example_events.cpp` межмодовый hot reload: `load_with_base(base, temp.path, store, tags)` → `host.set_def_registry(store.view())` → `load_mod` обоих примеров → правка `example_events/scripts/init.lua` + `bump_mtime` → `CHECK(reload_changed()==1)`, новый `on_event` срабатывает, старый снят, `on_tick` соседа `example_crops` жив; затем обратное направление (правим crops, events жив).
2. Положить `tasks/evidence/M44-MODDING-04.0048a7bb.{build,test,zone}.log` (rc + хвост) из точных команд `checks` (`build/tasks/M44-MODDING-04`), добавить их в `evidence:` task yaml и `critic.report`; отдельно зафиксировать, что `LastTestsFailed.log` 16:34:14 — stale до правки. Прогнать `scripts/validate-tasks.sh --strict tasks/M44/modding_scripts_fix.yaml`.
3. Завести `contract_request`/задачу архитектору на read-only defs-binding в `LuaHost` (или явно задекларировать порядок в контракте/README) — иначе строгий `on_load` примера нельзя использовать через контракт; попутно выровнять README «on_tick считает тики» с ранним `return` на `dt == nil`.

## evidence

- `build/tasks/M44-MODDING-04/Testing/Temporary/LastTest.log` — final run 16:34:55: `modding_hot_reload` 133 assertions / 12 cases, `modding_lua` 30 / 5, `modding_mods` 113 / 17, все `Test Passed`; строка `example_events: event event:mod_signal_flare` подтверждает, что новый `on_event` (с `print`) исполнялся в тесте.
- `build/tasks/M44-MODDING-04/Testing/Temporary/LastTestsFailed.log` — mtime 16:34:14, содержит `40:modding_hot_reload`; это прогон ДО правки `test_example_events.cpp` (mtime 16:34:46), т.е. stale, не результат final-прогона.
- `tasks/evidence/` — только `README.md`; формального evidence по DoD **нет** (см. `[major] process`).
- `git diff --stat 1b7c230a 0048a7bb` — 12 файлов, все в `mods/**` и `tests/modding/**`; контракт/`src` не тронуты.
- Свой прогон не делал: final-лог снят на 9 с позже последней правки теста (16:34:46 → 16:34:55) и на 2 мин раньше коммита (16:36:59), т.е. соответствует диффу.
