# Critic report — `M47-MED-FOLLOWUP`

- task: `M47-MED-FOLLOWUP` «Медицина: follow-up по ревью M46-MED-01»
- commit: `b6539dd` — «M47-MED-FOLLOWUP: link entities_body in tests, explicit fever step, ancestor-aware amputate»
- zone: `src/entities/medical/**`, `tests/entities/medical/**`
- date: `2026-12-16`
- critic: `critic`

Ограничение входа: в этой сессии `shell` запрещён (`git diff --stat`/`git show`
недоступны). Код прочитан из рабочего дерева; `HEAD = 587f3be` линейно включает
`b6539dd` (`.git/logs/HEAD:362`), следующие 5 коммитов (DATA/WORK/JUSTICE/
CULTURE/ECON) медицинскую зону не трогают. Тесты и сборку заново не
перезапускал — взял из evidence; build-лог только «ninja: no work to do»,
поэтому свежесть компиляции evidence сам по себе не доказывает (см. minor).

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | `tests/entities/medical/CMakeLists.txt` линкует `entities_body` вместо прямой компиляции `src/entities/body/body_factory.cpp`; parity-тест проверяет `risk.severity == body::scar_severity` на той же сетке | выполнено | `tests/entities/medical/CMakeLists.txt:25-34`: `add_executable` без чужого TU, `target_link_libraries(... PRIVATE entities_medical entities_body)`, include-путь `src/entities/body` только для приватного `body_factory.hpp` (прецедент `tests/combat/melee/CMakeLists.txt:20-29`); `src/entities/medical/CMakeLists.txt` по-прежнему без `entities_body`. `test_medical.cpp:923-969`: на сетке depth/size/layer добавлено `CHECK(risk.severity == nd::body::scar_severity(body, layered, rules))` (строки 954-957) и для severed/unknown. |
| 2 | `medical_healing.cpp`: убрано `step < 1 -> 1`; падение лихорадки квантуется явно и согласовано с 20 Гц (накопитель или 1 dK/tick); тест «3120->3101 за N тиков» и Delayed проверяется отдельно от infection=0.4 | выполнено | `src/entities/medical/medical_healing.cpp:103-122`: принудительной единицы нет, шаг = `min(diff, static_cast<int>(rate*dt))`; `fever_rise_per_s = fever_fall_per_s = 20.0f` (`medical_system.hpp:296-297`) → при 20 Гц ровно 1 dK/tick, комментарий в шапке параметров и `treatment_queue`/`medical_healing` честно фиксирует отсутствие накопителя. `test_medical.cpp:755-774` — `REQUIRE(kBaseTickHz == 20)`, цикл 3120→3101, `CHECK(ticks == 19)`; `test_medical.cpp:740-752` — Delayed/Minimal по температуре без инфекции и ран (3110 vs 3109). Оговорка: спек-число `fever_fall_per_s = 5` разошлось с кодом 20 (см. code major). |
| 3 | `amputate()` проверяет ancestor-aware `part_detached` вместо `part_severed`; тест «ампутация родителя -> amputate(ребёнок) == Severed»; `created_tick` при ампутации — тик завершения операции или явно задокументирован | выполнено | `src/entities/medical/medical_system.cpp:449-454`: `if (detail::part_detached(body, health, part))` → `SurgeryReject::Severed`; шапка `medical_system.hpp:373-378` прямо говорит про ancestor-aware и `now` как тик завершения. `test_medical.cpp:892-921`: ампутация не-vital предка 10 → `amputate(11)` = `performed=false`, `Severed`, `wounds.size()==1`, `death_cause == VitalOrgan`. `treatment_queue.cpp:342-346`: `apply(Amputation)` передаёт `now`, не `task.queued`; `test_treatment_queue.cpp:282-297`: `created_tick == 77 != 42`; `treatment_queue.hpp:114-116` и `:76-77` документируют владение. `test_medical.cpp:856-865` проверяет `created_tick == 77` напрямую. |
| 4 | изменения только в зоне, контракты/схемы не менялись, старые тесты зелёные | выполнено (с оговоркой evidence) | Файлы прочитаны: только `src/entities/medical/**` и `tests/entities/medical/**`; `include/contracts/entities.hpp` и схемы не затронуты; `entities_medical` не линкует `entities_body`. `tasks/evidence/M47-MED-FOLLOWUP.worktree.test.log`: rc 0, 2/2 passed (`medical` 0.47 s, `medical_perf` 0.82 s). Build-лог формально rc 0, но «ninja: no work to do» (см. code minor). |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | Все четыре заявленных фикса корректны: линковка `entities_body` убирает хрупкость теста; `step < 1 -> 1` удалён, шаг явный `min(diff, int(rate*dt))`; `amputate` ancestor-aware через `part_detached`; `created_tick` = тик завершения (`now`) и в `amputate`, и в `TreatmentQueue::apply`, с документирующими комментариями. Минус: дефолт `fever_fall_per_s` стал 20 вместо 5 из принятой спеки §2.1 D (без записи D-022+), хотя фактическая динамика на 20 Гц не изменилась (было и стало 1 dK/тик). |
| tests | 4 | Покрыты все пункты acceptance: `ticks == 19` на 3120→3101, Delayed по температуре отдельно от infection=0.4, ампутация предка → `Severed` + `VitalOrgan`, `created_tick == 77` напрямую и через очередь (`77 != 42`), parity `leaves_scar` и `scar_severity`. Минусы: `CHECK(risk.severity == expected_severity)` — точное равенство float между двумя TU; нет теста на `dt ≠ 1/20` (квантование/обнуление шага) и на подъём лихорадки 3101→3120. |
| zone | 5 | Правки только в `src/entities/medical/**` и `tests/entities/medical/**`; модуль `entities_medical` не тянет body-зону, `entities_body` линкуется только в тестовый бинарник как в прецеденте combat/melee; контракты/схемы не менялись, новых зависимостей нет. |
| need | 5 | Прямое закрытие actions `M46-MED-01.3e17995`: убрана прямая компиляция чужого TU (падение при росте body-зоны), устранена скрытая правка `step < 1 -> 1` (зависимость от частоты тика и подмена 5 dK/с на 20), закрыт дубль severed-раны при ампутации ребёнка после предка. |
| loop/balance | 5 | Игровой цикл и баланс не меняются: при 20 Гц лихорадка как и раньше падает/растёт на 1 dK/тик; исправлена только внутренняя согласованность параметра. Ампутация предка перестаёт «продавать» вторую операцию на ребёнке (не тратит `max_wounds`, не поднимает боль) — это закрытие дыры, а не новая кнопка. |
| ux/clarity | 4 | Комментарии в `medical_system.hpp`, `medical_healing.cpp`, `treatment_queue.hpp/.cpp`, шапке `test_medical.cpp` объясняют квантование, владение `temperature_dk`, `now`→`created_tick` и тестовую линковку. Минус: спека `docs/design/m47-health-scars-justice.md:159` всё ещё заявляет `fever_fall_per_s = 5`, т.е. документация и код разошлись. |

## code

```text
[major] docs/design/m47-health-scars-justice.md:159 vs
    src/entities/medical/medical_system.hpp:297 — принятая спека (D-015) и
    её §2.1 D фиксируют `fever_rise_per_s = 20`, `fever_fall_per_s = 5` dK/с,
    а код поменял дефолт `fever_fall_per_s` на 20 dK/с без записи D-022+
    (шапка спеки: «новые числа меняются только новой записью D-022+»).
    Сценарий: следующая задача по термальной системе/лечению/бенчу напишет
    тест или настройку из спеки (спад 19 dK за ~3.8 с при 5 dK/с) и получит
    расхождение в 4 раза; либо дизайнер решит, что лихорадку можно лечить
    медленнее, не зная, что фактический тик уже идёт 1 dK/тик. По факту
    поведение при 20 Гц не изменилось (раньше `step<1→1` тоже давал 1 dK/тик),
    поэтому это не регрессия баланса, но код и принятая спека противоречат
    друг другу. Исправить вне зоны этой задачи: designer либо фиксирует
    D-022/D-обновление §2.1 D с `fever_fall_per_s = 20` (1 dK/тик при 20 Гц),
    либо возвращает 5 dK/с и требует накопитель в `Health`/`MedicalSystem`
    отдельной задачей.

[minor] tests/entities/medical/test_medical.cpp:957 — parity проверяет
    `risk.severity == expected_severity` точным равенством float между
    `entities_medical` и `entities_body`. Сейчас выражения совпадают
    побитово и тест зелёный, но при смене флагов/оптимизации одной цели
    (FMA-контракция, разные target_compile_options) тест может упасть на
    последнем бите без изменения семантики. Заменить на
    `CHECK(std::fabs(risk.severity - expected_severity) <= 1e-6f)` (или
    сравнение с допуском). Это не блокер: логика parity верна.

[minor] tests/entities/medical/test_medical.cpp:755-774 — тест фиксирует
    только дефолтный `dt = 1/20` и спад; шаг `static_cast<int>(rate*dt)`
    при `dt < 1/20` даёт 0 dK/тик (температура замирает), при `dt > 1/20`
    — прыжок на несколько dK, а подъём 3101→3120 не проверяется числом
    тиков. Это осознанно задокументировано в комментарии (накопителя нет),
    но границу стоит закрепить тестом (например, `tick(dt=0.025)` на 100
    тиков оставляет 3120, `tick(dt=0.1)` снимает 2 dK/тик), чтобы будущая
    правка не вернула скрытый минимум шага или не сломала согласование с
    20 Гц.

[minor] tasks/evidence/M47-MED-FOLLOWUP.worktree.build.log — снова
    `rc: 0`, но `ninja: no work to do`, команда без
    `bash scripts/configure-task.sh M47-MED-FOLLOWUP` из `checks.build`, имя
    логов `.worktree.` вместо sha. Тест-лог (2/2 passed) снят в той же
    секунде, что и build, т.е. формально подтверждает зелёный `ctest`, но
    не доказывает пересборку именно диффа `b6539dd` после правок. Для
    строгого DoD переснять `build`/`test` под `M47-MED-FOLLOWUP.b6539dd.*`
    командой из yaml (как и планировалось в `tasks/batches/m46-rework.md`
    для этой задачи).

зона: ok — только `src/entities/medical/**` и `tests/entities/medical/**`;
      `include/contracts/entities.hpp` и схемы не тронуты; `entities_medical`
      не линкует `entities_body` (только тестовый бинарник, как в
      combat/melee). Оговорка: в этой сессии `git diff --stat` недоступен
      (shell запрещён); список файлов сверен по рабочему дереву и
      `.git/logs/HEAD` (следующие 5 коммитов медицинскую зону не трогают).
тесты: ok по acceptance; не хватает: допуска в parity-сравнении severity,
      теста поведения лихорадки при `dt != 1/20`, числа тиков для подъёма
      3101→3120; evidence build-лог снят как «no work to do».
риски: расхождение спеки (`fever_fall_per_s = 5`) и кода (20) приведёт к
      ложным ожиданиям в следующих задачах/тестах до записи D-022+;
      точное float-равенство parity-теста хрупко к смене флагов сборки;
      отсутствие накопителя делает лихорадку нулевой при частоте тика выше
      20 Гц — задокументировано, но не закреплено тестом.
```

## design

```text
[major] docs/design/m47-health-scars-justice.md:159 — принятая спека и
    D-015 называют `fever_fall_per_s = 5` dK/с, код выставил 20 dK/с ради
    явного 1 dK/тик. В игре при 20 Гц разницы нет (раньше `step<1→1` давал
    те же 1 dK/тик), но дизайн-документ теперь описывает другое поведение;
    следующая задача по лихорадке/термальной системе будет спорить с кодом.
    Альтернатива: designer фиксирует D-022 (явное квантование 1 dK/тик,
    `fever_fall_per_s = 20`) и обновляет §2.1 D, либо оставляет 5 dK/с и
    заводит накопитель отдельной задачей. Не блокер этой follow-up-задачи:
    acceptance прямо разрешил вариант «1 dK/tick».

нужность: высокая — задача закрывает три реальных долга из ревью M46-MED-01:
    хрупкую прямую компиляцию чужого body-TU в medical-тесте, скрытую
    подмену скорости лихорадки (`step < 1 -> 1`), и повторную severed-рану
    при ампутации ребёнка после ампутации предка (лишняя боль/слот
    `max_wounds`). Без этого модульная медицина ломалась при изменении
    body-зоны и давала игроку нелогичную цену второй операции.
игровой цикл: усиливает шаг «защити → вылечи»: ампутация предка теперь
    последовательно делает ребёнка уже отделённым (нельзя дважды заплатить
    болью/раной), `created_tick` severed-раны описывает завершение операции,
    что нужно хронику/логу/сейву. Новых механик и кнопок не добавляет.
баланс: изменений на 20 Гц нет — лихорадка поднимается/спадает на 1 dK/тик
    как раньше; ампутация ребёнка после предка больше не тратит ресурс и не
    добавляет боль (закрыта микро-дыра, а не новая доминирующая стратегия).
    Отдельной механики/жаропонижающего по-прежнему нет (D-004/D-005).
фан: руками игрок по-прежнему выбирает «ампутировать или лечить/дебридить»;
    этот коммит не добавляет решений, но убирает несправедливый повторный
    штраф и делает последствия операции честными для лога и будущего UI.
упростить: ничего не нужно срезать: правка минимальна (линковка цели, 20
    строк ясного шага лихорадки, одна проверка `part_detached`, передача
    `now`). 80% ценности уже здесь за ~20 строк; расширять сетку parity или
    вводить накопитель в этой задаче не требуется.
выбросить/отложить: запись D-022+ и синхронизацию числа `fever_fall_per_s`
    со спекой — отдельной micro-задачей designer/оркестратора; накопитель
    дробного шага лихорадки — если/когда появится не-20-Гц проход или
    термальная система; пересъёмку evidence под sha — после коммита.
```

## verdict

`approve`

Все пункты acceptance выполнены, контракты и зона не нарушены, блокеров в
`code`/`design` нет. Major про расхождение числа `fever_fall_per_s` (5 в
спеке vs 20 в коде) не блокирует эту follow-up-задачу (acceptance прямо
разрешил вариант «1 dK/tick» и фактическая динамика на 20 Гц не изменилась),
но оркестратор обязан закрыть его записью D-022+/обновлением спеки designer
либо накопителем отдельной задачей.

## actions

1. Designer/оркестратор: синхронизировать `fever_fall_per_s` —
   `docs/design/m47-health-scars-justice.md:159` (`5` dK/с) против
   `src/entities/medical/medical_system.hpp:297` (`20` dK/с): записать
   D-022+ «явное квантование 1 dK/тик при 20 Гц, `fever_fall_per_s = 20`» с
   правкой §2.1 D, либо вернуть 5 dK/с и завести отдельную задачу на
   накопитель дробного шага в `Health`/`MedicalSystem`.
2. В `tests/entities/medical/test_medical.cpp:957` заменить точное
   `CHECK(risk.severity == expected_severity)` на допуск
   (`std::fabs(risk.severity - expected_severity) <= 1e-6f`) и добавить в
   тест лихорадки (`:755-774`) кейсы на границу `dt`: подъём 3101→3120 за
   19 тиков при `1/20`, при `dt = 1/25` температура не меняется (шаг 0),
   при `dt = 0.1` — 2 dK/тик, закрепив явное квантование.
3. Переснять evidence под `tasks/evidence/M47-MED-FOLLOWUP.b6539dd.{build,test}.log`
   командой `checks` из yaml (с `bash scripts/configure-task.sh
   M47-MED-FOLLOWUP` и реальной компиляцией вместо `ninja: no work to do`),
   чтобы лог доказывал сборку именно диффа `b6539dd`.

## evidence

- `tasks/evidence/M47-MED-FOLLOWUP.worktree.build.log` — rc 0, команда
  `cmake --build build/tasks/M47-MED-FOLLOWUP --target entities_medical
  entities_medical_tests -j 2`, вывод `ninja: no work to do` (оговорка в
  code minor: не доказывает свежую пересборку диффа).
- `tasks/evidence/M47-MED-FOLLOWUP.worktree.test.log` — rc 0,
  `ctest --test-dir build/tasks/M47-MED-FOLLOWUP -R medical
  --output-on-failure`: 2/2 passed (`medical` 0.47 s, `medical_perf` 0.82 s),
  взято для acceptance #4.
- Код и тесты прочитаны целиком: `src/entities/medical/{medical_system.hpp,
  medical_system.cpp,medical_healing.cpp,medical_detail.hpp,treatment_queue.hpp,
  treatment_queue.cpp,CMakeLists.txt}`, `tests/entities/medical/{test_medical.cpp,
  test_treatment_queue.cpp,CMakeLists.txt}`, `src/entities/body/body_factory.{hpp,cpp}`,
  `src/entities/body/health_system.cpp` (точки `scar_severity`),
  `include/contracts/entities.hpp`, `tasks/M47/med_followup.yaml`,
  `docs/design/m47-health-scars-justice.md`, `docs/design/DECISIONS.md` (D-015),
  `tasks/reviews/M46-MED-01.3e17995.md`, `tests/combat/melee/CMakeLists.txt`,
  `.git/logs/HEAD` (коммит `b6539dd`).
- `git diff --stat`/`git show`/перезапуск сборки и тестов недоступны (shell
  запрещён в сессии); evidence-логи использованы как есть, повторно ничего
  не запускал.
