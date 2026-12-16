# Critic report — `M47-JUSTICE-FOLLOWUP`

- task: `M47-JUSTICE-FOLLOWUP`
- commit: `db436234e9b4` (`db43623`, 4 файла; после коммита до HEAD `587f3be` файлы зоны/контрактов не менялись)
- zone: `src/sim/justice/**`, `tests/sim/justice/**`, `tests/integration/**`
- date: `2026-12-16`
- critic: `critic`

Дифф: `src/sim/justice/justice.hpp` (2 комментария + `static_assert(kMaxEvidence <= 255)`),
`tests/sim/justice/test_theft.cpp` (+129 строк: два новых `TEST_CASE` и шапка), плюс два
лога в `tasks/evidence/`. `justice.cpp` не менялся; `include/contracts/sim.hpp` и схемы не
тронуты; `tests/integration/**` не изменялся. Изменения поведения модуля нет — только
фиксация контракта D-003/D-016 тестами и комментариями.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | `tests/sim/justice/test_theft.cpp`: 8 повторов одного DefId приняты + 9-я улика (повтор) -> kNoCase; вес kTheftWitnessWeight=35 не меняется без новой записи D-0NN | выполнено | `test_theft.cpp:196–246`: `REQUIRE(kMaxEvidence == 8)`, `REQUIRE(kTheftWitnessWeight == 35)`; 8×DefId 7 через `report_theft` → дело создано, `evidence.size()==8`, `is_valid_crime`, `evidence_count==8`, `suspicion==100`, `Guilty`, `Fine`; 9×DefId 7 → `report_theft == kNoCase`, `is_valid_crime == false`, `record_crime`/`restore_case == kNoCase`, счётчик дел не растёт. Комментарий-запрет на смену веса без D-0NN — `justice.hpp:77`; сам вес заморожен в D-003 (`docs/design/DECISIONS.md:57`) |
| 2 | интеграционный save->load для Theft с 8 уликами (включая повторы) сохраняет дело и evidence_count | выполнено (в пределах зоны; полный sidecar — follow-up) | `test_theft.cpp:248–316`: суд над Theft с 8 уликами-повторами `{7,7,7,8,8,9,9,9}`, перечисление judged-дел как в writer sidecar v11, `restore_case` в новый `JusticeSystem`, сверка всех полей дела, `evidence_count==8`, `suspicion==100`, `check_same_result` с `evaluate_case`, идемпотентность повторного restore. Оговорка: тест не сериализует байты и живёт в `tests/sim/justice`, а не в `tests/integration`; полный sidecar v11/v14 round-trip — `src/main.cpp` (зона интегратора) и `tests/integration`, явно вынесен в follow-up (D-003, шапка `test_theft.cpp:249–253`, задание оркестратора). `tests/integration/sim` к `main.cpp` доступа не имеет, так что байтовый round-trip здесь физически вне зоны |
| 3 | старые тесты justice зелёные; лимит kMaxEvidence=8 согласован с sidecar v11 (u8 count) | выполнено по evidence + чтением | `tasks/evidence/M47-JUSTICE-FOLLOWUP.worktree.test.log`: `rc: 0`, `1/1 justice Passed 0.05 sec` — одна цель `sim_justice_tests` содержит все старые и новые кейсы (`tests/sim/justice/CMakeLists.txt:9–15,43`); новых удалённых/отключённых тестов в диффе нет. Согласование: `justice.hpp:55–61` (`static_assert(kMaxEvidence <= 255)` + комментарий), `test_theft.cpp:254–255,275`; `src/main.cpp:7259,8088–8090` (writer u8/loader `> kMaxEvidence → reject`) не тронуты. Оговорка по качеству evidence — minor в `code` (build log `ninja: no work to do`, команда ctest в логе уже `checks.test`) |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | граница «8 повторов принято / 9-й повтор отвергнут целиком» проверена на всех трёх входах (`report_theft`, `record_crime`, `restore_case`), `evidence_count==8` и `suspicion==100` доказывают, что повторы считаются поштучно, а не свёрнутой qty; константы заморожены `static_assert` и `REQUIRE`. Минус — сообщение `static_assert` неточно: u16 нужен только при `>255`, а предел именно 8 держится D-003 и тестом, не компилятором |
| tests | 4 | оба запрошенных кейса есть, отказ на 9-й повтор проверен вместе с отсутствием роста `case_count()`, round-trip проверяет перечисление judged-дел → `restore_case` → `evaluate_case` parity. Не хватает реальной сериализации sidecar (вне зоны) и `checks.test` в явном виде (`-R 'justice|sim_integration'`) — лог снят с `-R justice` |
| zone | 5 | только `src/sim/justice/justice.hpp`, `tests/sim/justice/test_theft.cpp` + два лога в `tasks/evidence/`; `include/contracts/sim.hpp`, схемы, `main.cpp`, `tests/integration/**` не тронуты; после `db43623` файлы зоны не менялись |
| need | 3 | для игрока по-прежнему ничего: источник краж — D-016/follow-up, `report_theft` в `src/` не подключён этой задачей. Ценность — страховка контракта D-003 перед подключением источника краж (8 повторов = гарантированная вина в пределах лимита; 9 = отказ, а не тихий сейв с обрезанным u8) |
| loop/balance | 4 | числа не двигаются: `kTheftWitnessWeight=35`, `kMaxEvidence=8`, `kEvidenceWeight=20` заморожены комментарием и тестом; повторы — принятое решение D-003, не новый кноб; qty-семантика явно зафиксирована (D-016 передаёт ровно 1 улику) |
| ux/clarity | 4 | комментарии в `justice.hpp` и шапка `test_theft.cpp` описаны точно, включая ссылку на D-003/D-016 и «sidecar v11 u8». Мелкая шероховатость: заголовок теста называет in-memory копирование «save->load round-trip», хотя сериализации нет |

## code

```text
[minor] tasks/evidence/M47-JUSTICE-FOLLOWUP.worktree.build.log — лог снят в
  21:44:51, коммит в 21:48:31, и вывод сборки — `ninja: no work to do`:
  лог не доказывает, что новые TEST_CASE в `test_theft.cpp` были
  скомпилированы после последней правки. Плюс `test.log` снят командой
  `ctest ... -R justice`, а `checks.test` в `tasks/M47/justice_followup.yaml:16`
  требует `-R 'justice|sim_integration'`; интеграционный тест в этом прогоне
  не запускался (в диффе `tests/integration` не менялся, так что риск низкий).
  Не блокер: rc: 0 в обоих логах, полная сборка/CI — обязанность интегратора
  (§4.6), но интегратору стоит пересобрать цель с реальной компиляцией и
  приложить лог с командой из `checks.test`.

[minor] tests/sim/justice/test_theft.cpp:248–316 — тест назван «save->load
  round-trip», но не сериализует ничего: `saved_crimes`/`saved_verdicts` —
  in-memory копии, `static_cast<std::uint8_t>(stored_crime->evidence.size()) == 8`
  тривиально истинно при `size()==8` и не воспроизводит u8-каст writer'а
  `src/main.cpp:7259`. Регрессия в writer/loader sidecar (порядок полей,
  каст, лимит при load `main.cpp:8088–8090`) этим тестом не ловится.
  Полный sidecar v11/v14 round-trip — вне зоны этой задачи, но тест стоит
  либо честно назвать `restore_case round-trip keeps 8 repeated evidence`,
  либо заменить/дополнить реальным sidecar-тестом в follow-up.

[minor] src/sim/justice/justice.hpp:59–61 — текст `static_assert`: «raising
  kMaxEvidence requires u16 counts and a new sidecar version» верно только
  для подъёма выше 255; подъём до 9..255 пройдёт assert, хотя сломает
  D-003 и reject-контракт. Фактический предел 8 держат комментарий, D-003 и
  `REQUIRE(nd::kMaxEvidence == 8)` в тесте. Достаточно уточнить формулировку
  («u8 count допускает <=255; предел 8 — D-003») — не блокер.

зона: ok — src/sim/justice/justice.hpp, tests/sim/justice/test_theft.cpp,
  tasks/evidence/M47-JUSTICE-FOLLOWUP.worktree.{build,test}.log; контракты
  (include/contracts/sim.hpp), схемы, src/main.cpp, tests/integration не тронуты
тесты: оба acceptance-кейса покрыты, старые тесты не выключены; нет реального
  sidecar round-trip (вне зоны) и явного прогона `-R 'justice|sim_integration'`
риски: инвариант «8 повторов = вина / 9 = отказ» держится тестом и D-003, а
  формат sidecar (`u8 evidence_count`) — `static_assert` только против >255.
  При подключении D-016 (`1 улика` на кражу) путь повторов станет редким, но
  останется «одной кнопкой» гарантированной вины при суммарном весе улик 160
  (принято D-003). Отключённых тестов и правок вне зоны нет.
```

## design

```text
[minor] Игроку в этом диффе ничего не видно: `report_theft` по-прежнему не
  вызывается из `src/`; появление краж — follow-up по D-016 (`src/main.cpp`:
  недостача 1 еды/камня → до 3 свидетелей в радиусе 8 → `report_theft`,
  15+20+35=70 при свидетеле / 15+20=35 Acquit без него). Ценность коммита —
  защита контракта D-003 до появления потребителя, а не фича для игрока.

[minor] Тест не доказывает байтовый сейв, а именно там был исходный риск
  (M44-JUSTICE-07: ветка «хранить >8» ломала u8 count в sidecar v11). Пока
  доказательство остаётся логическим («writer пишет только валидные дела»),
  а не экспериментальным. Альтернатива: follow-up-задача с реальным
  round-trip sidecar в зоне интегратора, где сравниваются `evidence_count`
  до/после load и reject при повреждённом count.

нужность: низкая-средняя — как страховка контракта перед D-016 и закрытие
  action 3 ревью M44-JUSTICE-07; прямой ценности для игрока на этом этапе нет
игровой цикл: не меняет петлю; усиливает шаг «защити» только на бумаге —
  суд над кражей уже описан, но кражи в `src/` не появляются
баланс: 15 база + 35 свидетель (один очевидец = порог 50) + 20 за улику,
  повторов до 8 → потолок 100; всё заморожено комментарием, D-003 и тестами,
  новых кнобов нет
фан: в этом диффе нулевой — ни украсть, ни поймать, ни простить игрок не может;
  ценность появится с D-016 и смягчающей «нуждой» (отложена D-003)
упростить: шапку `test_theft.cpp` можно сократить; сам тест
  `save->load round-trip` — либо переименовать, либо заменить реальным
  sidecar-тестом в follow-up
выбросить: ничего из коммита; правки минимальны (комментарии + assert + два
  теста), удалять нечего
```

## verdict

`approve`

## actions

1. Интегратору: пересобрать `build/tasks/M47-JUSTICE-FOLLOWUP` (`sim_justice` + `sim_justice_tests`) так, чтобы лог показывал реальную компиляцию изменённых файлов (не `ninja: no work to do`), прогнать точную команду из `checks.test` — `ctest --test-dir build/tasks/M47-JUSTICE-FOLLOWUP -R 'justice|sim_integration' --output-on-failure` — приложить логи в `tasks/evidence/` и заполнить `tasks/M47/justice_followup.yaml` (`evidence`, `critic.verdict: approve`, `critic.report: tasks/reviews/M47-JUSTICE-FOLLOWUP.db43623.md`).
2. Завести/зафиксировать follow-up (D-003/D-016, зона интегратора): интеграционный тест полного sidecar v11/v14 round-trip для Theft с 8 уликами (включая повторы) в `src/main.cpp` + `tests/integration` — writer `evidence_count` (u8) → loader (`> kMaxEvidence` reject) — и подключение источника краж по D-016 (`1` улика, до 3 свидетелей, `report_theft`), чтобы сейв и кражи были доказаны, а не выведены.
3. В follow-up (или micro-fix в зоне `tests/sim/justice/**`): переименовать тест `theft save->load round-trip keeps 8 repeated evidence` в `restore_case`-round-trip либо заменить на реальный sidecar-тест; там же уточнить текст `static_assert` в `src/sim/justice/justice.hpp:59–61` (u16 нужен только при `>255`, предел 8 держит D-003).

## evidence

- `tasks/evidence/M47-JUSTICE-FOLLOWUP.worktree.build.log` — `rc: 0`, команда `cmake --build build/tasks/M47-JUSTICE-FOLLOWUP --target sim_justice sim_justice_tests -j 2`, но хвост `ninja: no work to do` (см. minor в `code`).
- `tasks/evidence/M47-JUSTICE-FOLLOWUP.worktree.test.log` — `rc: 0`, `1/1 Test #58: justice Passed 0.05 sec`, `100% tests passed out of 1`; команда в логе `-R justice` (не совпадает с `checks.test` `-R 'justice|sim_integration'`). Отсюда взят статус acceptance #3.
- Перезапуск сборки/тестов не выполнялся: shell в сессии критика ограничен `git *`, evidence зелёный и соответствует диффу (кроме оговорок выше); полная сборка/интеграционный прогон — обязанность интегратора (§4.6).
- Найдено чтением диффа `git show db43623` и файлов: `src/sim/justice/justice.hpp:48–78` (комментарии, `static_assert`, константы), `tests/sim/justice/test_theft.cpp:196–316` (граница 8/9 и round-trip), `src/sim/justice/justice.cpp:200–268,389–421,482–494` (`is_valid_crime`/`investigate_crime`/`restore_case`/`report_theft`), `src/main.cpp:7259,8088–8090` (u8 `evidence_count` в v11), `tests/sim/justice/CMakeLists.txt:9–15,43` (цель `sim_justice_tests`/CTest `justice`), `docs/design/DECISIONS.md:52–60,191–199` (D-003, D-016), `tasks/reviews/M44-JUSTICE-07.95bc831.md` (actions 2–3).
