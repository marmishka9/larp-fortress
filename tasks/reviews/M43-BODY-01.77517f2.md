# Critic report — `M43-BODY-01`

- task: `M43-BODY-01`
- commit: `77517f2` (фикс поверх `3d8cf55`; `git show --stat 77517f2` — 9 файлов, только body + evidence)
- zone: `src/entities/body/**`, `tests/entities/body/**`
- date: `2026-12-16`
- critic: `critic`

Проверен повторный дифф `77517f2` против предыдущего `needs work` (`3d8cf55`).
Проверки заново не запускались: взяты `tasks/evidence/M43-BODY-01.fix.{build,test,bench}.log`
(build rc 0; test rc 0, `entities_body` passed 14.87 s; bench rc 0, фильтр `*10k*`,
`config=Release(NDEBUG) p50_ms=0.1124 p95_ms=0.1200 budget_ms=1.000`).
В worktree параллельно изменены только `tasks/**`, `docs/**`, `scripts/ci.sh`, `README.md`
(чужие зоны); `src/entities/body/**` и `tests/entities/body/**` в worktree чистые.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | Condition/Scar: после healing глубокой раны создаётся шрам с part/severity | выполнено (в модуле) | `HealthSystem::heal` → `leaves_scar`/`add_scar`; тесты `deep wound heals into one permanent scar`, `fracture leaves a scar...`, `medical erosion before heal does not erase the scar` (severity совпадает с контролем). В production `heal` по-прежнему не вызывается — принятый follow-up по D-004. |
| 2 | шрам снижает эффективность функций части, не убивает; лечение его не убирает | выполнено | `body_factory.cpp:286-297`: `part_efficiency = max(kScarFunctionLostEfficiency, 1 - scar_penalty)`, 0 только `part_detached`/`part_destroyed` (ампутация/некроз); `effective_functions`/`function_count` при `>= 0.2` сохраняют функцию; `part_destroyed` со шрамами по умолчанию `0.2 < 0.2` = false; `heal` не трогает `scars`; тесты `stacked scars do not reach zero`, `two deep wounds of one arm do not remove grip`, `zero efficiency comes only from amputation or necrosis` зелёные. Соответствует D-004. |
| 3 | 10k тиков/1000 тел в бюджете, тесты границ | выполнено | `fix.bench.log`: Release(NDEBUG), 1000 тел × 10 000 тиков, `p95_ms=0.1200 < budget_ms=1.000` (`docs/PERFORMANCE.md:38`), 8509 assertions, rc 0; `test_body.cpp:504-521` дополнительно проверяет 0 аллокаций в `heal(BodyState&)` при существующем шраме. Границы покрыты: ампутация, некроз, внешний push (ампутация) с эрозией, merge в слот `max_wounds` после эрозии, missing origins (save/load), эрозия medical, severed/deferred/dead. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | Blocker D-004 закрыт (`part_efficiency` пол 0.2, 0 только ампутация/некроз). `wound_origins` больше не индекс-в-индекс и не чистится целиком: сопоставление по ключу `created_tick+part+type+severed`, `match_index` транзиентен, `clear()` удалён; merge обновляет key/geometry максимумом; `heal(BodyState&)` без временного `compacted` и без аллокаций на компактизации. Остаточные края: коллизия ключа при одинаковом `created_tick` (два попадания одной частью/типом в один тик; внешний push с `created_tick=0`), и `heal`/модель не восстанавливают `integrity` слоёв (см. code/design). |
| tests | 4 | Floor проверяется напрямую (`add_scar` → 0.2, Grip жив, `part_destroyed` false) и через heal; новые тесты на внешний push, merge в `max_wounds`, save/load без origins, ампутацию/некроз; release-бенч печатает config/p50/p95/budget. Не хватает теста на коллизию ключа (две раны части/типа в один `created_tick`) и явного теста на внешний `erase` (удаление) чужой раны; бенч 1000 тел меряет тик с 0 активных ран (наследие M5-теста). |
| zone | 5 | `git show --stat 77517f2`: `src/entities/body/{body_factory,health_system}.{hpp,cpp}`, `tests/entities/body/{test_body,test_scars}.cpp`, `tasks/evidence/M43-BODY-01.fix.*.log`; `include/contracts/entities.hpp` не тронут; worktree-правки не в зоне задачи. |
| need | 3 | SPEC §12.4 требует шрамы; механика в модуле, но игрок её не видит до follow-up (вызов `heal` из medical, сейв `scars`/`wound_origins`, статус/UI) — D-004 фиксирует это как отложенное. |
| loop/balance | 3 | Прошлый design-blocker снят: сумма шрамов больше не отнимает Grip/функцию (пол 0.2). Но в реальной модели `integrity` слоёв не восстанавливается ничем (`heal` её не трогает, medical пишет только `depth/size/bleeding/...`), поэтому два пробития до кости подряд в одну руку всё ещё дают некроз всех слоёв (`0.2 − 0.8 ≤ 0.15`) и эффективность 0 — тест это обходит ручным `integrity = 1.0`. Это не сумма шрамов (D-004 буквально соблюдён), но «фабрика калек» из мотивации D-004 остаётся до решения про восстановление тканей/реабилитацию. |
| ux/clarity | 4 | Комментарии подробные, ссылки на D-004, инвариант `wound_origins` описан в `health_system.hpp`. Мелочи: комментарий «Алокаций нет» в `heal(BodyState&)`/`heal_impl` неточен — новый шрам всё ещё может сделать `scars.push_back`; ограничение ключа (одинаковый `created_tick`) не задокументировано. |

## code

```text
[blocker] нет — предыдущий blocker D-004 закрыт: body_factory.cpp:286-297 (`max(0.2, 1 - penalty)`),
          тесты `stacked scars do not reach zero`, `two deep wounds of one arm do not remove grip`,
          `zero efficiency comes only from amputation or necrosis`; 0 только part_detached/part_destroyed
          (ампутация/некроз).

[major] design/баланс — tests/entities/body/test_scars.cpp:307-312 ручным `integrity = 1.0` отключает
        некроз, чтобы изолировать сумму шрамов. Это НЕ маскирует фикс пола (он проверен напрямую через
        add_scar и через второй heal в том же тесте: severity 1.0, efficiency == 0.2, Grip жив), но
        показывает реальный остаточный сценарий: в модели `apply_damage` одно пробитие до кости (60 Дж,
        penetration 0.8) снимает 0.8 integrity со ВСЕХ слоёв (остаётся 0.2), `heal` integrity не
        восстанавливает, medical тоже не восстанавливает. Две глубокие раны в одну руку подряд → все
        слои ≤ 0.15 → `part_destroyed`/некроз → эффективность 0 и потеря Grip без ампутации, независимо
        от шрамов. D-004 формально не нарушен («полная потеря — только ампутация/некроз»), но мотивация
        «фабрика необратимых калек» не исчезает к моменту интеграции heal. Закрыть отдельной задачей:
        либо восстановление `integrity` слоёв при заживлении/реабилитации (с кнобом и тестом «две глубокие
        раны подряд, обе зажили → нет некроза и нет Grip=0»), либо явно записать в DECISIONS, что
        накопленная травма слоёв = некроз и это принятая цена; в этой задаче не блокер (вне acceptance),
        но нужно до подключения `heal` к medical.

[minor] src/entities/body/health_system.cpp:214-217, 393-410 — ключ `created_tick+part+type+severed`
        недостаточно уникален: два попадания одной частью/типом в один `state.tick` (два
        `apply_damage` без `tick`) дают одинаковые ключи, и после эрозии один из снимков может
        сопоставиться не с той раной/потеряться; внешний `Wound` с дефолтным `created_tick=0` тоже
        коллизирует с раной тика 0. Практически до ампутации (`severed`) и разных типов не доходит, но
        лучше завести в follow-up контрактное поле id/origin в `Wound` (как предлагал D-004) или хотя бы
        тест и комментарий об ограничении.

[minor] src/entities/body/health_system.cpp:517-524, 527-533 — комментарий «Алокаций нет» верен для
        компактизации origins/wounds, но `heal_impl` → `add_scar` делает `scars.push_back` при новом
        шраме. Уточнить формулировку («без аллокаций, кроме роста scars при новом шраме»), чтобы не
        вводить интегратора в заблуждение.

[minor] tasks/evidence/M43-BODY-01.fix.*.log — имена не по `tasks/evidence/README.md` (`<short-sha>`
        или `worktree`), а `tasks/M43/body_scars.yaml` в worktree всё ещё ссылается в `evidence` на
        старые `.worktree.{build,test,bench}.log` (сняты до фикса). Release-бинарник доказан строкой
        `config=Release(NDEBUG)` в bench-логе (в build-логе только пересборка test_scars/линк, но новый
        print появился в выводе, значит бинарь свежий); отдельного release build-лога нет.
        Переименовать/обновить evidence и `critic.report` при закрытии.

зона: ok — src/entities/body/**, tests/entities/body/**, tasks/evidence/**; контракты не тронуты.
тесты: ok — floor, внешний push, merge после эрозии, save/load без origins, ампутация/некроз, 10k
       Release p95; добавить (minor) тест коллизии ключа и внешний erase.
риски: sidecar-ключ coллайд на одинаковом `created_tick`; `heal` не восстанавливает integrity, поэтому
       до интеграции и решения про восстановление тканей две тяжёлые раны одной части = некроз;
       heal(BodyState&) аллоцирует только при создании нового шрама (подтверждено тестом с 0 alloc
       при существующем).
```

## design

```text
[blocker] нет — design-blocker прошлого ревью (необратимая потеря функции от суммы шрамов,
          тест «efficiency can reach zero») снят: `part_efficiency` живой части ≥ 0.2, Grip/функции
          сохраняются, ноль только ампутация/некроз.

[major] Сценарий из D-004 всё ещё достижим другим путём: боец получает две глубокие раны в одну руку
  подряд; после первой все слои имеют integrity 0.2, `heal`/medical integrity не восстанавливают, вторая
  рана обнуляет слои → некроз → эффективность 0. Тест «two deep wounds» обходит это ручным сбросом
  integrity в 1.0, честно объясняя причину, поэтому это не маскировка фикса пола, а выявленный
  пробел модели заживления. Альтернатива: задача на восстановление `integrity` слоёв при заживлении
  (медленное, с кнобом) или явная запись в DECISIONS, что накопленный урон слоёв = некроз; решить до
  подключения `heal` к medical, иначе интеграция принесёт игроку «фабрику калек» несмотря на пол
  шрамов.

[minor] Sidecar `wound_origins` вместо контрактного поля в `Wound`/`close_wound()` (D-004): после фикса
  он уже устойчив к push/erase/resize/merge (тесты это покрывают), но ключ без уникального id раны и
  необходимость тащить sidecar в save/интеграцию остаются долгом. Не блокер этой задачи: ключ —
  разумный компромисс в рамках зоны без правки frozen-контракта.

нужность: средняя — SPEC §12.4 требует шрамы; польза для игрока появится после follow-up интеграции
  (heal из medical-тика, сейв, вывод штрафа в статус), которая по D-004 отложена.
игровой цикл: усиливает «защити» (цена боя — постоянный дебафф, но не смерть и не калека с нулём) и
  «добудь» (медицина); пока дублирует медицинское заживление, т.к. heal в игре не вызывается.
баланс: перекос в необратимость от суммы шрамов устранён (пол 0.2, есть смысл «жить со шрамом»);
  остаточный риск — накопительный некроз от повторных тяжёлых ран без восстановления integrity
  (см. major).
фан: решения «перевязать сейчас или рискнуть инфекцией» станут значимее, когда шрам виден и влияет на
  работу; сейчас решений в минуту не добавляет (модульный код).
упростить: до первого потребителя достаточно Scar + heal(BodyState) со стабильным снимком + пол
  эффективности; расширять API шрамов дальше не нужно.
выбросить: не выбрасывать; sidecar-ключ заменить на контрактное поле/close_wound(), если архитектор
  согласует в follow-up.
```

## verdict

`approve`

## actions

1. Завести follow-up задачу «заживление: восстановление integrity слоёв» (или зафиксировать в `docs/design/DECISIONS.md`, что накопленный урон слоёв = некроз) и включить в неё тест «две глубокие раны одной руки подряд (без ручного сброса integrity), обе зажили → эффективность не 0, Grip сохранён» — иначе после подключения `heal` к medical сценарий D-004 воспроизводится через некроз.
2. Добавить в `tests/entities/body/test_scars.cpp` тест `scar: two wounds same tick same part/type keep origins` (два `apply_damage` без `tick`, эрозия обеих ран, `heal` → severity/слои как у контроля) либо задокументировать ограничение ключа и запросить у архитектора уникальный id раны/origin в `Wound`.
3. Обновить bookkeeping вне кода: переименовать/добавить evidence по схеме `tasks/evidence/M43-BODY-01.<77517f2>.{build,test,bench}.log` (включая release build-лог), переключить `tasks/M43/body_scars.yaml` `evidence` с `.worktree.*` на fix-логи и прописать `critic.report: tasks/reviews/M43-BODY-01.77517f2.md`; уточнить комментарий «Алокаций нет» в `health_system.cpp:521` (новый шрам → `scars.push_back`).

## evidence

- `tasks/evidence/M43-BODY-01.fix.build.log` — rc 0, `cmake --build ... --target entities_body entities_body_tests -j 2`, пересобраны `test_scars.cpp` и линк (хвост лога; свежесть body-объектов косвенно подтверждена новой строкой bench-вывода).
- `tasks/evidence/M43-BODY-01.fix.test.log` — rc 0, `ctest ... -R body`, `entities_body` passed 14.87 sec, 100% tests passed.
- `tasks/evidence/M43-BODY-01.fix.bench.log` — rc 0, `./build/tasks/M43-BODY-01-release/bin/entities_body_tests '*10k*'`, `[body][bench] bodies=1000 ticks=10000 config=Release(NDEBUG) p50_ms=0.1124 p95_ms=0.1200 budget_ms=1.000 debug_relaxed=false budget_source=docs/PERFORMANCE.md:38`, 8509 assertions in 1 test case. Заново не запускалось.
- `git show --stat 77517f2` — 9 файлов: `src/entities/body/{body_factory,health_system}.{hpp,cpp}`, `tests/entities/body/{test_body,test_scars}.cpp`, `tasks/evidence/M43-BODY-01.fix.{build,test,bench}.log`; `include/contracts/entities.hpp` не затронут.
- `src/entities/body/body_factory.cpp:286-297, 315-355` — пол `max(kScarFunctionLostEfficiency, 1 - scar_penalty)`, `effective_functions`/`function_count`/`part_destroyed` согласованы.
- `src/entities/body/health_system.cpp:208-249, 357-440, 513-607` — ключ снимков `created_tick+part+type+severed`, `assign_origins_to_wounds`/`record_wound_origin`, in-place компактизация origins в `heal_impl`, `clear()` удалён.
- `src/entities/body/health_system.cpp:300-315` — один cut 60 Дж/penetration 0.8 снимает 0.8 с каждого слоя (integrity 0.2); восстановления integrity в `src/` нигде нет (`grep integrity`), `heal` его не делает (`health_system.hpp:55-56`).
- `tests/entities/body/test_scars.cpp:249-338, 560-599` — тесты пола, двух ран (ручное `integrity=1.0` на :307-312), ампутации/некроза; `:600+` — внешний push, merge в `max_wounds`, missing origins.
- `tests/entities/body/test_body.cpp:426-538` — 10k-бенч с печатью config/p50/p95/budget, 0-alloc heal-блок.
- `docs/design/DECISIONS.md:62-70, 72-89` — D-004 (фиксация на момент ранения, полная потеря функции — только ампутация/некроз, follow-up интеграции/сейва) и D-005 (обязательность D-004 для повторного ревью).
- `tasks/evidence/README.md:8-17` — схема имени лога `<task-id>.<short-sha>.<check>.log` (использовано `fix`).
