# Critic report — `M47-BODY-01`

- task: `M47-BODY-01`
- commit: `d4af774..8029949` (HEAD `8029949`, «M47-BODY-01: close_wound API, scar cap 0.5, tissue restore, Release p95 bench»)
- zone: `["src/entities/body/**", "tests/entities/body/**"]`
- date: `2026-12-16`
- critic: `critic`

Изменения только в зоне задачи + evidence: `src/entities/body/{body_factory.hpp,body_factory.cpp,health_system.hpp,health_system.cpp}`, `tests/entities/body/{test_body.cpp,test_scars.cpp}`, `tasks/evidence/M47-BODY-01.worktree.{build,test,bench}.log`; контракты `include/contracts/**` и схемы не тронуты. Сборку/тесты/бенч заново не запускал — взял из evidence (build rc 0, `entities_body` 16.15 s passed, Release p95 0.1376 ms < 1.0 ms). Дополнительно сверил дифф с `tasks/M47/body_origins.yaml`, спекой §2.1 A–B/§7, D-004/D-015, ADR-0017 и `tasks/reviews/M47-ARCH-01.042e7c35.md`.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | После медицинской эрозии глубокой резаной раны (`depth 0.8×size`, `size 0.4×size`, кровь остановлена, `infection 0.2`) `close_wound` создаёт ровно 1 шрам с part/tissue_layer исходной раны и severity по снимку (не 0), даже если depth/size обнулены | выполнено | `health_system.cpp:644-701` и `apply_wound_closure` (`:599-618`): снимок ищется по `match_index` после `assign_origins_to_wounds`, `judged` берёт depth/size/tissue_layer из `WoundOrigin` (`captured`), шрам считается по `judged`, не по эродированной ране. Тест `close_wound: eroded deep wound keeps origin layer and severity` (`test_scars.cpp:988+`) воспроизводит ровно числа (0.08/0.04 м, layer 3), проверяет контроль `leaves_scar == false` по текущей геометрии, шрам 1, `part == 2`, `tissue_layer == origin_layer`, `severity == kScarMaxPenalty` (0.5, не 0). |
| 2 | Два глубоких шрама на одной части дают `part_efficiency == 0.5` (кап 0.5), `effective_functions`/`function_count` для Grip/Movement не теряют функцию; эффективность 0 даёт только `part_detached`/`part_destroyed` | выполнено | `body_factory.cpp:290-302` (`max(1 - kScarMaxPenalty, 1 - scar_penalty)`), `body_factory.hpp:118` (`kScarMaxPenalty = 0.5f`). Тест `scar: two deep scars cap at 0.5 and keep grip and movement` (`test_scars.cpp:1125+`): две глубокие раны на каждой из частей 2/3, `close_wound` после эрозии, `part_efficiency == 0.5`, `effective_functions`/`function_count` сохраняют Grip и Movement, `death_cause == None`. Некроз/ампутация: `scar: zero efficiency comes only from amputation or necrosis` + новый блок `necrotic_closed` (`test_scars.cpp:665-687`) — закрытие раны на разрушенной части не «оживляет» её, эффективность 0. |
| 3 | `add_scar` и `scar_penalty` не превышают 0.5: сумма 0.5+0.5+0.5 даёт 0.5, старые ожидания 1.0 обновлены тестом | выполнено | `body_factory.cpp:226-236, 264-288`: `severity` одного `Scar` капается в `kScarMaxPenalty`, `scar_penalty` капает сумму в 0.5 (вход `clamp01`). Тест `test_scars.cpp:294-319`: `add_scar(0.5)+add(0.3) → 0.5`, повторный `add(0.5) → 0.5`, вектор из трёх `Scar{2,0.5}` даёт `scar_penalty == 0.5`. Старые ожидания `1.0`/`kScarFunctionLostEfficiency` в `test_scars.cpp:215-223, 525, 619-623, 635` обновлены; тестов не отключали. |
| 4 | `close_wound` закрывает ровно одну рану, удаляет её снимок и компактизирует `wound_origins`; после amputate снимки остальных ран не сбрасываются, недостающие помечаются `captured=false`; `heal` без снимков (v2–v13) не падает и использует текущую геометрию, повторный `heal` шрам не удаляет и не уменьшает | выполнено (с оговоркой) | `health_system.cpp:676-693` закрывает одну рану (`erase`) и компактизирует origins in-place, оставляя чужие снимки; `test_scars.cpp:847-1100` проверяет закрытие 0-й из двух, сохранение снимка второй, затем закрытие второй и пустой origins, отказы (незрелая/size/infection==0.5/bleeding/мёртвое/severed/индексы 0/99). Amputate-push (`test_scars.cpp:1051+`): чужой снимок сохранён, severed-рана без снимка трактуется как `captured=false` (поведенческий fallback, явная запись `captured=false` в `wound_origins` не создаётся — см. code major 2/риски). Fallback без снимков (`test_scars.cpp:800-845`): `origins.clear()`, `heal` использует текущую геометрию и не падает; повторный `heal` `closed == 0`, `scars.size() == 1`, severity/layer/permanent не меняются. |
| 5 | 1000 тел с открытыми ранами и шрамами: 10 000 тиков в бюджете 1.0 мс (лог в evidence) | выполнено | `test_body.cpp:428-552`: каждому телу теперь даётся открытая лёгкая резаная рана (часть 6) + половине — шрам от закрытой глубокой; 10 000 тиков, проверка «не аллоцирует» сохранена. Evidence `tasks/evidence/M47-BODY-01.worktree.bench.log`: Release p50 0.1293 ms, p95 0.1376 ms, `budget_ms=1.000`, `budget_source=docs/PERFORMANCE.md:38` (строка §2 «Раны, кровотечение, медицина» = 1,0 мс), rc 0, дата 22:31:19 (сборка 22:29:24, тест 22:30:17, коммит 22:31:29 — свежесть правдоподобна). |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | `close_wound` корректен по контракту семантики: условия зрелости с защитой от NaN (негативные сравнения), поиск снимка по ключу, fallback на текущую геометрию, удаление ровно одной раны, компактизация origins без аллокаций, `heal` оставлен batch-обёрткой с прежним предикатом без `size`. Кап 0.5 согласован в `add_scar`/`scar_penalty`/`part_efficiency`. Минусы: (а) новый дефолт `healed_layer_integrity = 1.0` меняет задокументированное поведение `heal` («закрытие раны не восстанавливает integrity») и не отражён в спеке/D-015; (б) в заголовке не зафиксирован postcondition сдвига индексов после удаления раны; (в) комментарий в `close_wound` про «match_index сдвигается» не соответствует коду (сброс в `kInvalidWoundIndex`, что безопасно, т.к. следующий вызов заново сопоставляет по ключу). |
| tests | 4 | Покрыты все пункты acceptance: эрозия→шрам, кап и функция Grip/Movement, `add_scar`/`scar_penalty` 0.5+0.5+0.5, «ровно одна» + компактизация, amputate-push, fallback без снимков, повторный heal, некроз после закрытия, границы инфекции 0.5/кровотечения/severed/мёртвого тела/индексов, перф 10k с открытой раной и шрамом. Пробелы: нет теста на закрытие средней/последней раны (индекс != 0), на явную запись `captured=false` в origins, на `healed_layer_integrity = 0`/частичное значение и членский `close_wound` с кастомными параметрами, на границы `size == closed_wound_size_m` и `bleeding == min_bleeding` (принимающая сторона). |
| zone | 5 | Все правки в `src/entities/body/**` и `tests/entities/body/**`; `include/contracts/**`/схемы не тронуты; `Wound` остался 36 байт. Evidence-логи в `tasks/evidence/` — конвенционная зона проверки, не правка кода. |
| need | 4 | Задача закрывает §2.1 A Body и §7 Body: без `close_wound`/снимков медицинская эрозия стирала бы шрам глубокой раны, без капа 0.5 два шрама навсегда отнимали бы Grip/Movement (фабрика калек из M43-BODY-01). Пока это модульный API без consumer в `main.cpp` (интеграция — M47-MAIN-01), игрок изменений не увидит, но работа — необходимое звено и по acceptance закрыта. |
| loop/balance | 4 | Кап 0.5 — прямое исправление необратимого перекоса «две глубокие раны → функция потеряна навсегда»: один тяжёлый шрам/серия дают 0.5 эффективности, полная потеря — только ампутация/некроз. `healed_layer_integrity = 1.0` доп. страхует от накопления урона слоёв до некроза, но снимает и долгую цену повторных ранений и не согласован с числами спеки (§4) — это стоит либо закрепить решением, либо выключить по умолчанию. |
| ux/clarity | 4 | Заголовки и комментарии подробно объясняют семантику `close_wound`, кап, fallback, происхождение снимков; тесты читаемые, сценарии соответствуют acceptance. Минус: нет явной фразы о сдвиге индексов ран при `true` (тривиальная ловушка для main-цикла), неточный комментарий о сдвиге `match_index`, evidence назван `.worktree` и без `configure-task`/zone-check. |

## code

```text
[blocker] —

[major] src/entities/body/health_system.hpp:142-147, 299-303 и
    health_system.cpp:614-642 — новый кноб `healed_layer_integrity` с дефолтом
    1.0 и восстановление integrity слоёв при закрытии раны меняют прежнюю
    зафиксированную в заголовке (`health_system.hpp:55` до правки: «Закрытие
    раны не восстанавливает integrity слоёв — рубец и есть остаточный ущерб»)
    семантику `heal`/`close_wound`, но отсутствуют в принятой спеке
    (§2.1 A, §4 «Тюнинг-кнобы») и в D-015; §4 спеки говорит, что новые числа
    меняются только новой записью D-023+. Сценарий через 6 месяцев:
    балансировщик читает §4/D-015, считает, что повторные раны копят урон
    слоёв до некроза, а фактически каждая закрытая рана возвращает слои
    0..origin_layer к 1.0, и некроз возможен почти только от одного
    катастрофического удара или пачки невылеченных ран. Задача в goal это
    просит, поэтому не блокер, но нужно либо решение D-0NN (кноб, диапазон
    0..1, дефолт, правило «detached/destroyed не оживают», слои только
    закрытой раны), либо дефолт 0 для сохранения старого поведения + тесты
    на 0/частичное значение.

[major] src/entities/body/health_system.hpp:212-225 (и ADR-0017 §1) —
    не зафиксирован postcondition сдвига индексов после успешного
    `close_wound`: API позиционный, на `true` рана удаляется из
    `health.wounds` через `erase`, индексы > wound_index сдвигаются на −1.
    Это был явный major/action в `tasks/reviews/M47-ARCH-01.042e7c35.md`
    (action 1b), и в ADR он так и не появился. Сценарий: M47-MAIN-01 пишет
    `for (i = 0; i < wounds.size(); ++i) if (close_wound(state, i)) ...` —
    после закрытия первой из двух созревших ран вторая перескакивается и
    остаётся открытой (инфекция/боль висят, хотя медицинский тик её довёл).
    Дописать в `health_system.hpp` (и попросить архитектора/оркестратора
    синхронизировать ADR-0017): «при `true` рана удалена, индексы >
    wound_index сдвигаются на −1; вызывающий не делает `++i` после `true`
    (или обходит с конца)» — и закрепить это в acceptance M47-MAIN-01.

[major] src/entities/body/health_system.cpp:679-693, tests/entities/body/
    test_scars.cpp:1097-1121 vs docs/design/m47-health-scars-justice.md
    §2.1 G / D-015 — после внешнего push (amputate) `wound_origins.size()`
    может быть меньше `health.wounds.size()` (в тесте 1 снимок на 2 раны,
    после закрытия старой — 0 снимков на 1 severed-рану), и явной записи
    `captured=false` для недостающей раны модуль не создаёт. Поведенчески
    fallback верный, но v14-блок спеки требует `origin_count ==
    wounds.size()` и «amputate добавляет captured=false, не сбрасывает
    чужие снимки». Если M47-MAIN-01 сериализует `state.wound_origins`
    как есть, round-trip/валидация `origin_count != wounds.size()` упадёт
    или потеряет снимок severed-раны. Либо в BODY materialize-ить
    `captured=false` для непарных ран (инвариант «одна запись на рану»),
    либо явно зафиксировать в M47-MAIN-01, что сериализация идёт по
    `health.wounds` с подстановкой `captured=false` для отсутствующих
    снимков, и покрыть это тестом (заодно закрыть пробел теста: явная
    запись `captured=false` в origins сейчас не тестируется).

[minor] src/entities/body/health_system.cpp:679-693 — комментарий обещает
    «их match_index сдвигается под новую позицию раны», а код сбрасывает
    `moved.match_index = kInvalidWoundIndex` и теряет позицию; это
    безопасно (следующий вызов `assign_origins_to_wounds` сопоставляет по
    ключу, тест проверяет `match_index == kInvalidWoundIndex`), но
    комментарий врёт — поправить на «сбрасывается, сопоставление по ключу
    на следующем вызове».

[minor] tests/entities/body/test_scars.cpp — нет тестов на: закрытие раны
    по индексу > 0/в середине списка; границы `size ==
    closed_wound_size_m` и `bleeding == min_bleeding` (должны закрывать);
    NaN в `bleeding/infection/size` (должно быть `false`); отсутствие
    явной `captured=false`-записи; `healed_layer_integrity = 0` (старое
    поведение) и кастомные `HealthParams` через членский
    `HealthSystem::close_wound`.

[minor] tasks/evidence/M47-BODY-01.worktree.{build,test,bench}.log —
    evidence назван `.worktree`, а не по sha `8029949`; build-лог снят
    командой без `bash scripts/configure-task.sh M47-BODY-01` из
    `checks.build`; bench-лог снят вручную с отдельного
    `build/tasks/M47-BODY-01-release`, хотя в `checks` yaml нет `bench`;
    zone-check лога нет. Логи свежие и зелёные (build rc 0 реально
    пересобирает `body_factory.cpp`/`health_system.cpp` и линкует
    `entities_body_tests`; test rc 0, `entities_body` 16.15 s; bench rc 0,
    p95 0.1376 ms) — не блокер, но для строгого DoD переснять точными
    командами `checks` под именем по sha.

зона: ok — src/entities/body/{body_factory,health_system}.{hpp,cpp},
      tests/entities/body/{test_body,test_scars}.cpp; include/contracts/**
      и data/schema/** не тронуты; evidence — конвенционная зона проверки.
тесты: по acceptance ok (эрозия→шрам, кап 0.5, restore, «ровно одна»,
      компактизация, amputate-push, fallback без снимков, повторный heal,
      некроз, границы, 10k perf); не хватает тестов из minor выше —
      средний индекс, явный `captured=false`, `healed_layer_integrity=0`,
      принимающие границы size/bleeding, NaN.
риски: (1) M47-MAIN-01 при наивном цикле `for (i...) ++i` пропустит
      соседнюю созревшую рану после успешного close_wound (нужен
      postcondition в заголовке и безопасный обход в main);
      (2) v14-сериализация `origin_count == wounds.size()` разойдётся с
      `wound_origins.size()` после внешнего severed-push, если main не
      подставит `captured=false` по ранам;
      (3) недокументированный кноб `healed_layer_integrity = 1.0` тихо
      меняет долгосрочный баланс урона тканей;
      (4) `restore_healed_tissues` опирается на `judged.tissue_layer`
      снимка (глубина на момент ранения), а не на текущий — это
      согласовано с origin-логикой, но при будущем лечении «глубже
      исходной раны» (операции/протезы) поведение надо пересматривать.
```

## design

```text
[major] Кноб `healed_layer_integrity = 1.0` (полное восстановление слоёв до
    `origin_layer` при каждом закрытии раны) не описан в спеке §2.1 A/§4 и
    D-015 и меняет прежнюю модель «рубец — остаточный ущерб, integrity не
    восстанавливается». Сценарий: игрок/дизайнер считает, что серия
    неглубоких ран без ампутации копит некроз части — теперь каждая
    созревшая рана откатывает слои к 1.0, и «хроническая» цена боя остаётся
    только в одном капнутом шраме 0.5; с другой стороны, это убирает
    несправедливый «фабрику некроза» от повторных перевязок. Само число
    не проверено acceptance и не имеет теста на 0/частичное значение.
    Альтернатива: закрепить D-0NN (дефолт 1.0, диапазон 0..1, слои 0..layer
    закрытой раны, detached/destroyed не оживают) и синхронизировать §2.1 A
    и §4; либо временно оставить старую семантику (`0`) до отдельной
    записанной задачи.

[major] postcondition сдвига индексов позиционного `close_wound` не
    зафиксирован ни в заголовке, ни в ADR-0017 (действие ARCH-01). В руках
    main-интегратора это тривиальный баг «пропуск второй созревшей раны
    после удаления первой»: житель остаётся с открытой раной/инфекцией,
    хотя очередь и медик отработали, и игрок не понимает, почему. Не менять
    принятую сигнатуру — дописать правило обхода (не инкрементировать
    индекс после `true` / идти с конца / собрать индексы заранее) и
    проверить его тестом M47-MAIN-01 на двух созревших ранах.

[minor] tests/evidence — для DoD стоит переснять evidence по sha `8029949`
    точными командами `checks` (с `configure-task.sh`), добавить zone-check
    лог и явно вписать bench-команду в `checks` yaml; тогда задача
    закрывается без ручных оговорок.

нужность: высокая — кап 0.5 закрывает необратимый перекос M43 (два шрама
    отнимали Grip/Movement навсегда), а `close_wound`+снимки — блокер
    интеграции медицинского тика/сейва v14: без него глубокая рана после
    эрозии закрывается без шрама, и §2.1 A/§7 Body не реализуемы.
игровой цикл: усиливает шаги «защити → вылечи» и «добудь» (цена боя —
    постоянный, но ограниченный 0.5 шрам; повторная рана усиливает шрам до
    капа, а не убивает функцию); сам по себе модульный API не добавляет
    новых решений в минуту — витрина появится в M47-MAIN-01 через
    `sc_scars`/`sc_work_efficiency`/труд и save v14. Ни один шаг не
    дублирует: лечение по времени остаётся у TreatmentQueue.
баланс: кап 0.5 — правильная альтернатива «одной кнопки»: шрамы всегда
    стоят до 50% эффективности части и не обратимы (протезы/реабилитация
    вне рамок), но не приводят к 0 без ампутации/некроза; `add_scar`
    усиливает единственную запись до капа. Восстановление integrity до 1.0
    — единственный неоговорённый сдвиг баланса (см. major выше).
фан: руками игрок по-прежнему решает «рейд сейчас или стена/лекарства»,
    «сколько грядок на ослабленные руки»; шрамы дают понятную причину
    беречь людей, а не отправлять их в мясорубку, и не наказывают
    безвозвратно одним случайным ударом.
упростить: ничего из реализованного не лишне; можно не держать два
    публичных входа (`nd::body::close_wound` и членский
    `HealthSystem::close_wound`) — но членский уже документирован и
    тестируем, оставить как есть.
выбросить: не выбрасывать; отложить до отдельной задачи — реабилитацию/
    протезы (уже вне рамок §6), дробные/частичные значения
    `healed_layer_integrity` сверх 0/1 и ручной выбор лечения в UI.
```

## verdict

`approve`

Блокеров в `code`/`design` нет, acceptance 1–5 выполнены (пункт 4 — с
оговоркой: недостающие снимки трактуются как `captured=false`, но явная
запись не материализуется). Три `major` (незаписанный кноб
`healed_layer_integrity = 1.0`; отсутствующий postcondition сдвига индексов
для MAIN-01; расхождение `wound_origins.size() < wounds.size()` с v14
`origin_count == wounds.size()`) закрываются отдельными действиями
оркестратора/дизайнера/архитектора до/внутри `M47-MAIN-01` — actions 1–3
ниже.

## actions

1. Дизайнер/оркестратор: выпустить запись D-0NN для
   `healed_layer_integrity` (диапазон 0..1, дефолт 1.0, восстанавливаются
   только слои `0..origin_layer` закрытой раны, `part_detached`/
   `part_destroyed` не оживают) и синхронизировать §2.1 A/§4
   `docs/design/m47-health-scars-justice.md` — либо вернуть дефолт `0.0f` в
   `HealthParams`, затем добавить тест «`healed_layer_integrity = 0` —
   integrity не растёт» и тест на частичное значение/членский
   `HealthSystem::close_wound` с кастомными параметрами.
2. Кодер BODY/оркестратор (до `M47-MAIN-01`): дописать в
   `src/entities/body/health_system.hpp` (и синхронизировать ADR-0017 §1)
   postcondition «на `true` рана удалена, индексы > `wound_index`
   сдвигаются на −1; вызывающий не делает `++i` после `true`» и закрепить
   в `M47-MAIN-01` тест на две созревшие раны + правило сериализации v14:
   `origin_count == wounds.size()` собирается по `health.wounds`, для ран
   без снимка (внешний severed-push) пишется запись `captured=false`; при
   желании materialize-ить её прямо в `close_wound`/`apply_damage`.
3. Кодер/исполнитель проверки: добавить тесты `close_wound` на закрытие
   средней/последней раны (индекс != 0), явную запись `captured=false` в
   `wound_origins`, принимающие границы `size == closed_wound_size_m` и
   `bleeding == min_bleeding`, NaN в полях раны; поправить комментарий в
   `health_system.cpp:679-693` про `match_index`; переснять evidence под
   `tasks/evidence/M47-BODY-01.8029949.{build,test,bench}.log` точными
   командами `checks` (с `bash scripts/configure-task.sh M47-BODY-01`),
   добавив zone-check лог и объявив bench в `checks` yaml.

## evidence

- `tasks/evidence/M47-BODY-01.worktree.build.log` — rc 0,
  `cmake --build build/tasks/M47-BODY-01 --target entities_body
  entities_body_tests -j 2`; в хвосте реальная пересборка
  `body_factory.cpp.o`/`health_system.cpp.o`, `test_body.cpp.o`/
  `test_scars.cpp.o`, линковка `entities_body_tests`.
- `tasks/evidence/M47-BODY-01.worktree.test.log` — rc 0,
  `ctest --test-dir build/tasks/M47-BODY-01 -R body --output-on-failure`:
  1/1 `entities_body` passed 16.15 s.
- `tasks/evidence/M47-BODY-01.worktree.bench.log` — rc 0,
  `./build/tasks/M47-BODY-01-release/bin/entities_body_tests '*10k*'`:
  `bodies=1000 ticks=10000 config=Release(NDEBUG) p50_ms=0.1293
  p95_ms=0.1376 budget_ms=1.000 budget_source=docs/PERFORMANCE.md:38`,
  11509 assertions, 1 test case passed.
- Прочитано: `tasks/M47/body_origins.yaml`, `tasks/reviews/_template.md`,
  `docs/design/m47-health-scars-justice.md` (§1–§7),
  `docs/design/DECISIONS.md` (D-004, D-015, D-017, D-023),
  `docs/adr/0017-m47-health-scars-justice-contract-freeze.md`,
  `tasks/reviews/M47-ARCH-01.042e7c35.md`,
  `tasks/reviews/M43-BODY-01.9450c15e.md`,
  `src/entities/body/{body_factory,health_system}.{hpp,cpp}`,
  `docs/PERFORMANCE.md:38`; `git diff --stat d4af774..8029949`,
  `git show --format=fuller --no-patch 8029949`,
  `git diff d4af774..8029949 -- src/entities/body/`,
  `git diff d4af774..8029949 -- tests/entities/body/`,
  `git status --porcelain -uall`.
- Сборку/тесты/бенч заново не запускал — evidence зелёное и свежее
  (22:29–22:31 vs коммит 22:31:29), команды соответствуют заявленным
  проверкам; расхождение имени `.worktree` и отсутствие `configure-task`
  в build-логе отмечены как minor.
