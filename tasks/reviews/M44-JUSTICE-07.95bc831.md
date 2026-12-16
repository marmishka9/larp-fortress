# Critic report — `M44-JUSTICE-07`

- task: `M44-JUSTICE-07`
- commit: `95bc831b622e` (повторное ревью после `1b7c230a`; HEAD `8480ed5`, файлы зоны после `95bc831` не менялись)
- zone: `src/sim/justice/**`, `tests/sim/justice/**`
- date: `2026-12-16`
- critic: `critic`

Дифф: 7 файлов — `src/sim/justice/justice.{hpp,cpp}`, `tests/sim/justice/test_{justice,theft,report}.cpp`,
плюс два лога в `tasks/evidence/`. Все правки кода/тестов в зоне; `include/contracts/sim.hpp`
не тронут; `docs/design/DECISIONS.md` (D-003) лежит отдельным коммитом `697bdc6`
(designer/оркестратор), не в этом диффе.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | `report_theft(thief,victim,witnesses,evidence,tick)`; один свидетель делает кражу Guilty | выполнено | `justice.cpp:482`, `witness_weight()` → 15+35=50 при `kGuiltThreshold=50`; `test_theft.cpp:109–129` (`suspicion == 50`, `Guilty`, `Fine`) |
| 2 | 3 одинаковые улики для Theft создают дело и считаются; `restore_case` сохраняет | выполнено | `test_theft.cpp:131–156` (3×DefId 7 → `evidence_count=3`, `suspicion=75`, `Fine`); `restore_case` с 8 уликами и повторами — `test_theft.cpp:215–253`, повтор идемпотентен, поля и результат совпадают; `is_valid_crime`/`restore_case` проверяют лимит (`justice.cpp:212,390`) |
| 3 | 9 разных улик/переполнение — отказ или clamp, задокументировано | выполнено | `is_valid_crime` возвращает `false` при `evidence.size() > kMaxEvidence` для всех типов (`justice.cpp:212`); ложное утверждение про round-trip сейва удалено, документация обновлена (`justice.hpp:48–54,124–129,268–274,347–357`); тесты: `theft with 9 evidence is rejected` (`test_theft.cpp:158–189`: 8 принято, 9 → `kNoCase` у `report_theft`/`record_crime`/`restore_case`), `theft with 300 evidence does not create a case` (`191–213`), Assault >cap (`test_justice.cpp:120–125`); арифметика 67→90 исправлена (`test_justice.cpp:229`, `test_report.cpp:185`) |
| 4 | 1000 дел <2 мс, старые тесты | выполнено по evidence | `tasks/evidence/M44-JUSTICE-07.worktree.test.log`: `ctest -R justice` → `1/1 justice Passed 0.06 sec`, `rc: 0` (perf-тест `1000 thefts are tried under 2 ms in Debug` входит в ту же цель `sim_justice_tests`); `build.log`: `rc: 0`, цель `sim_justice sim_justice_tests` собрана. Оговорка по логу — в `code/риски` |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | инвариант замкнут: `is_valid_crime` режет >8 для всех типов, `investigate_crime` больше не может увидеть >8, writer v11 (`u8 evidence_count`) пишет только валидные дела → регрессия сейва из прошлого ревью устранена; комментарий про round-trip удалён. Остаётся хрупкая связка «лимит = формат sidecar» — зафиксирована в D-003 как условие для будущего `kMaxTheftEvidence`/u16 |
| tests | 4 | все три запрошенных теста есть, граница 8/9 проверена для Theft (8 принято, 9 отвергнуто) и для Assault, 300 повторов — тоже; не хватает только интеграционного save→load и явной границы «8 повторов + 9-я» (покрыта косвенно 300-повторами) |
| zone | 5 | только `src/sim/justice/**`, `tests/sim/justice/**` + evidence-логи; контракты и схемы не тронуты; после `95bc831` файлы зоны не менялись |
| need | 3 | фикс закрывает реальный API-дефект и риск порчи сейва; для игрока по-прежнему невидим — источник краж в `main.cpp` вынесен в follow-up и явно записан в D-003 (`report_theft` в `src/` не вызывается) |
| loop/balance | 3 | `kTheftWitnessWeight=35` («один очевидец = вина») и повторы одного `DefId` до 8 → гарантированная вина теперь являются **принятым решением** D-003 с alternatives, а не случайным числом; альтернативы приговору (нужда/смягчение) отложены там же |
| ux/clarity | 5 | документация в шапках `justice.hpp`/`justice.cpp`, комментарии тестов и заголовок `test_theft.cpp` согласованы с поведением; устаревшая арифметика исправлена |

## code

```text
[minor] tasks/evidence/M44-JUSTICE-07.worktree.build.log:48 — лог сборки
  заканчивается `ninja: no work to do` после configure, а test.log снят в 16:28
  при коммите в 16:42. Формально rc: 0 и команда та же, что в checks, но лог не
  доказывает, что закоммиченное дерево было скомпилировано после последней
  правки: если кодер дописал тесты после прогона и не пересобрал, тест-лог
  относится к старому бинарнику. Не блокер (полная сборка — обязанность
  интегратора в §4.6), но интегратору стоит прогнать чистую пересборку
  `sim_justice_tests` и приложить лог с реальной компиляцией.

[minor] tests/sim/justice/test_theft.cpp:158 — граница проверена как «8 разных
  принято / 9 разных отвергнуто» и «300 повторов отвергнуто», но нет кейса
  «8 повторов одного DefId принято + 9-я улика (повтор) → kNoCase»: ошибка в
  порядке проверок size vs uniqueness для Theft прошла бы между этими двумя
  тестами. Одна строка в существующий тест.

[minor] src/main.cpp:7259 (вне зоны задачи, зона интегратора) — writer v11
  по-прежнему делает `static_cast<std::uint8_t>(crime->evidence.size())` без
  явной проверки. Сейчас безопасно, потому что в `cases_` могут попасть только
  записи, прошедшие `is_valid_crime`/`restore_case` (<= kMaxEvidence). Но если
  кто-то в будущем поднимет лимит или добавит путь записи в обход валидации,
  сейв снова разъедется. D-003 фиксирует, что такой шаг требует u16 counts и
  новой версии sidecar; хорошо бы продублировать это комментарием у writer.

зона: ok (src/sim/justice/justice.{hpp,cpp}, tests/sim/justice/test_{justice,theft,report}.cpp,
  tasks/evidence/M44-JUSTICE-07.worktree.{build,test}.log; контракты/схемы не тронуты)
тесты: все acceptance-состояния и отказ 9/300 покрыты; не хватает save/load
  round-trip Theft с 8 уликами (зона tester/integration) и границы «8 повторов + 1»
риски: лимит улик теперь жёстко сшит с sidecar v11 (`u8 count`); любое будущее
  расширение лимита без u16/новой версии sidecar снова сломает сейв — это
  зафиксировано в D-003, но держится на дисциплине, а не на компиляторе.
  Повторы одного DefId до 8 — принятый путь к гарантированной вине (D-003).
```

## design

```text
[minor] Источник краж в игре так и не подключён: `report_theft` не вызывается
  из `src/` (main.cpp заводит только Assault/Murder), поэтому игрок не увидит
  ни самой кражи, ни суда по ней. Это не спор о нужности — D-003 прямо
  фиксирует follow-up «недостача на складе/из сундука → nearby_witnesses() →
  report_theft» отдельной задачей. Пока задача для игрока невидима; закрывать
  её как «фича для игрока» нельзя, только как API-фикс и снятие риска сейва.

[minor] Повторы одного DefId как отдельные улики: 8 копий одного предмета =
  15 + 160 → потолок 100 → гарантированная вина. D-003 принимает это как
  следствие в пределах kMaxEvidence = 8, но когда появится источник краж,
  вызывающий передаст «один предмет из рук, один из сундука, запись в журнале»
  и получит 3+ улики из одной вещи. Альтернатива на follow-up: вес = число
  предметов (qty), либо вызывающий обязан передавать уникальные DefId в деле,
  а повторы трактовать как один предмет. Не блокер этого коммита (поведение
  зафиксировано D-003), но должно быть решено до подключения источника.

нужность: средняя — как API-фикс и устранение риска порчи сейва да, но для
  игрока ценность появится только после follow-up-интеграции (D-003)
игровой цикл: усиливает шаг «защити» (суд над вором) на бумаге; в петлю
  «исследуй → добудь → построй → защити» пока не входит — краж не бывает
баланс: один очевидец кражи = вина (15+35=50), улика весит 20, повторы до 8
  дают потолок 100; это теперь принятое решение D-003, а не скрытый кноб
фан: игроку пока нечего делать — ни украсть, ни поймать, ни простить;
  mitigating-нужда (голод/долг → Acquit/Warning) отложена в D-003
упростить: нечего — дифф уже сведён к одному условию `evidence.size() >
  kMaxEvidence` вместо ветки «хранить всё» и правки формата сейва
выбросить: ничего из этого коммита; удалённая ветка «хранить >8» и тест с
  9 уликами выброшены правильно
```

## verdict

`approve`

## actions

1. Интегратору: выполнить чистую пересборку `build/tasks/M44-JUSTICE-07`
   (`sim_justice` + `sim_justice_tests`) и `ctest --test-dir
   build/tasks/M44-JUSTICE-07 -R justice --output-on-failure`, приложить лог с
   реальной компиляцией (сейчас `build.log` кончается `ninja: no work to do`),
   и обновить `tasks/M44/justice_theft_fix.yaml` (`critic.verdict: approve`,
   `critic.report: tasks/reviews/M44-JUSTICE-07.95bc831.md`).
2. Завести follow-up задачу интегратора по D-003: в `src/main.cpp` подключить
   кражу (недостача на складе/из сундука → `nearby_witnesses()` →
   `report_theft(...)`) и добавить в `tests/integration` round-trip sidecar v11
   для Theft с 8 уликами (включая повторы), чтобы сейв и источник краж были
   доказаны, а не только выведены.
3. В задаче follow-up (или отдельной задаче дизайнера) закрыть оставшуюся
   границу: добавить тест `8 повторов одного DefId + 9-я улика → kNoCase` в
   `test_theft.cpp` и решить, трактуются ли повторы как количество предметов
   (qty) — вес `kTheftWitnessWeight=35` при этом не менять без новой записи D-0NN.

## evidence

- `tasks/evidence/M44-JUSTICE-07.worktree.build.log` — `rc: 0`, команда
  `cmake --build build/tasks/M44-JUSTICE-07 --target sim_justice sim_justice_tests -j 2`
  (но хвост `ninja: no work to do`, см. minor в `code`).
- `tasks/evidence/M44-JUSTICE-07.worktree.test.log` — `rc: 0`, `1/1 Test #58:
  justice Passed 0.06 sec`, `100% tests passed out of 1`; отсюда взят статус
  acceptance #4 (perf-тест входит в ту же тестовую цель).
- `docs/design/DECISIONS.md:52–60` — D-003 (status accepted, дата 2026-12-16,
  коммит `697bdc6`): фиксирует `kTheftWitnessWeight = 35`/один очевидец = вина,
  жёсткий отказ `evidence.size() > kMaxEvidence` для всех типов с повторами в
  пределах 8, отклоняет «хранить > kMaxEvidence» и откладывает
  `kMaxTheftEvidence`/u16 sidecar, а источник краж в `main.cpp` — follow-up.
- Перезапуск сборки/тестов не выполнялся: shell в сессии критика ограничен
  `git *` (permission denied), evidence зелёный и соответствует диффу.
- Найдено чтением: `src/sim/justice/justice.cpp:200–226,389–391`,
  `src/sim/justice/justice.hpp:48–70,124–129,268–274,347–357`,
  `tests/sim/justice/test_theft.cpp:158–253`,
  `tests/sim/justice/test_justice.cpp:120–125,229`,
  `tests/sim/justice/test_report.cpp:185`,
  `src/main.cpp:7259` vs `src/main.cpp:8088–8092` — формат v11 согласован
  с новым лимитом (writer пишет ≤8, loader отвергает >8).
