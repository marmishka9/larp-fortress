# Critic report — `M46-TESTDATA-01`

- task: `M46-TESTDATA-01`
- commit: `6b79680` (дифф `tests/data/validate/test_data_validator.cpp`; shell в сессии запрещён, содержимое проверено по файлу в HEAD, совпадающему с коммитом, и по `tasks/reviews/M46-DATA-01.f7862a9.md` / `batch-m46-rework.reviewer.md`)
- zone: `["tests/data/validate/**"]`, contracts: `["data/schema/**"]`
- date: `2026-12-16`
- critic: `critic`

Отдельное ревью по требованию `reviewer` батча `m46-rework`
(`tasks/reviews/batch-m46-rework.reviewer.md:11-25`): у задачи
`M46-TESTDATA-01` до сих пор не было собственного отчёта critic, а
`critic.report` в yaml указывал на ревью соседней задачи `M46-DATA-01`.
Содержательная правка — снятие хардкода `338` в тесте валидатора данных.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | в тесте нет хардкода 338; ожидание считается по def-файлам из data/** | выполнено (с оговоркой) | grep по `tests/data/validate/**` по `338\|339\|332` даёт только `test_data_validator.cpp:76: constexpr std::size_t kMinShippedDefs = 332u;` — литерала `338` и `== 338` в тесте нет. `count_shipped_def_files()` (строки 87-107) обходит `kDefDirectories` в `data/` и считает `.json`-файлы, тест сверяет `report.defs_checked >= def_files` (строка 172) и `>= kMinShippedDefs` (169). Оговорка: нижняя граница `332u` — по-прежнему магическое число, а сам список каталогов дублирует `validate_data.cpp::kDirectories` (см. minor ниже). |
| 2 | data_validate проходит на 339 дефах, 0 warnings/orphans | выполнено (с оговоркой) | `tasks/evidence/M46-TESTDATA-01.worktree.test.log`: `ctest -R data_validate --output-on-failure` → `1/1 Passed 0.07 sec`, `rc: 0`. Тест в этой же цели требует `report.ok()` (`errors.empty()`), `warnings.empty()`, `orphans.empty()` (строки 167-174) — на актуальном `data/**` это и есть проверка 0 warnings/orphans. Число 339 само в логе теста не напечатано (ctest без `-V` прячет stdout `print_report`), оно следует из `report.defs_checked >= def_files` и соседнего `data ok: 339 defs` (`tasks/evidence/M46-DATA-01.worktree.data.log`). |
| 3 | data/schema/** и контракты не менялись | выполнено | По диффу коммита `6b79680` и `tasks/reviews/batch-m46-rework.reviewer.md:183-187` (`git diff --name-only ... -- include/contracts data/schema ...` пусто) изменён только `tests/data/validate/test_data_validator.cpp`; `data/schema/**` и `include/contracts/**` не тронуты. |
| 4 | изменения только в tests/data/validate/** (плюс evidence) | выполнено | Единственный изменённый исходник — `tests/data/validate/test_data_validator.cpp`, что попадает в `zone`. Два лога в `tasks/evidence/M46-TESTDATA-01.*` — обязательные артефакты DoD, не код. Замечание: эти же логи продублированы в `tasks/M46/content_free.yaml:30-31` (minor, не нарушение зоны этого коммита). |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | `4` | Хардкод `338` убран, тест больше не падает при добавлении дефа. Проверка `defs_checked >= def_files` ловит молчаливый пропуск файла загрузчиком. Минусы: `==` заменено на `>=` (файл с двумя дефами или лишний def маскирует расхождение, хотя формат def «1 файл = 1 def»), и `count_shipped_def_files` молча `continue`-ит на отсутствующем каталоге. |
| tests | `4` | `data_validate` зелёный (0.07 s на актуальном дереве), все 8 кейсов файла сохранены, включая пустой набор (строки 271-282) и фикстуры на ошибки. Формат `format_summary` сверяется с `report.defs_checked` и `errors: 0`/`warnings: 0` (180-183), перф-бюджет 250 мс сохранён (176-178). Минус: нет отдельного теста на сам `count_shipped_def_files`/границу `kMinShippedDefs`, а ctest-лог без `-V` не фиксирует `339 defs` в выводе. |
| zone | `5` | Дифф ровно в `tests/data/validate/**`; `data/schema/**` (поле `contracts`) не тронут; evidence — допустимые артефакты. |
| need | `4` | Чинит хрупкий тест, который ломал бы CI на каждом новом def (что уже случилось на 338→339). Для тестовой гигиены полезно, но не меняет игру. |
| loop/balance | `5` | Игровой цикл, баланс и контент не затрагиваются — изменение чисто тестовое. |
| ux/clarity | `4` | Комментарии (73-80, 170-171) честно объясняют, зачем `count_shipped_def_files` и порог. Минус: комментарий говорит «Точное число не хардкодим», а рядом остаётся `332u` без обоснования, откуда это число. |

## code

```text
[blocker] нет.

[major] нет.

[minor] tests/data/validate/test_data_validator.cpp:76 — kMinShippedDefs = 332u
  остался магической константой вопреки комментарию 74-75 «точное число не
  хардкодим». Сценарий поломки: если из data/** случайно выпадут ~7 дефов
  одновременно с новым каталогом, отсутствующим в kDefDirectories, тест
  пройдёт на 332 существах и не заметит потерю; обратная сторона — при
  легитимном сокращении shipped-набора тест упадёт без понятной причины.
  Исправить: либо вычислять минимальный порог от известного baseline с
  комментарием-датой, либо убрать порог и оставить только сверку с
  count_shipped_def_files (>0).

[minor] tests/data/validate/test_data_validator.cpp:78-85 — kDefDirectories
  дублирует DirectoryMapping kDirectories из
  src/data/validate/validate_data.cpp:33-43 (все 17 каталогов совпадают,
  data/schema в списках нет). Сценарий поломки: следующий контент-коммит
  добавит каталог дефов в загрузчик/валидатор, но забудет про тест — проверка
  defs_checked >= def_files перестанет считать файлы этого каталога, а тест
  останется зелёным (потеря файлов в новом каталоге не поймается). Исправить:
  единый источник списка (экспортировать из include/contracts/data.hpp или
  фильтровать каталоги data/** по факту наличия .json с валидным def), а не
  копипасту.

[minor] tests/data/validate/test_data_validator.cpp:92-94,166-172 — при
  отсутствии каталога count_shipped_def_files молча continue-ит, а сверка
  `>=` слабее равенства; тест на пустой/переименованный подкаталог data/
  отсутствует. Не блокер, но потеря целого каталога дефов (например, plants)
  уменьшит def_files на 1-5 и останется выше kMinShippedDefs = 332.

[minor] tasks/evidence/M46-TESTDATA-01.worktree.build.log:47-48 — сборка
  сообщает «ninja: no work to do»: лог не доказывает перекомпиляцию
  изменённого test_data_validator.cpp (цель уже была собрана до правки).
  Тест при этом зелёный и соответствует HEAD-файлу (нет 338), поэтому не
  блокер; для строгости DoD лучше пересобрать с чистым `touch` файла или
  новым build-каталогом. В test.log:9-19 нет строки `data_validate: 339 defs`
  (ctest без `--verbose`), число 339 берётся из соседнего data-лога.

зона: ok — изменён только tests/data/validate/test_data_validator.cpp;
  data/schema/** и контракты не тронуты; 2 evidence-лога — артефакты DoD.
тесты: ok — data_validate проходит (0.07 s, rc 0 на дереве с 339 defs), все
  прежние кейсы (dangling, unreachable, recipe_without_machine, bad_json,
  unfinalized, empty) и бюджет 250 мс сохранены; сохранены проверки
  errors/warnings/orphans.empty(), format_summary сверяется с
  report.defs_checked. Чего не хватает: теста на рассинхрон каталогов/
  молчаливую потерю одного дефа (см. minor).
риски:
  - новый каталог дефов появится в загрузчике/валидаторе, но не в
    kDefDirectories теста → сверка defs_checked >= def_files его не увидит;
  - kMinShippedDefs = 332 останется магическим и будет требовать ручной
    синхронизации при легитимном сокращении данных;
  - в testdata_fix.yaml:24 critic.report всё ещё указывает на
    M46-DATA-01.f7862a9.md — после появления этого отчёта путь надо обновить,
    иначе blocker reviewer'а закроется только наполовину.
```

## design

```text
[minor] Не игровая механика: дифф только тестовый. Ценность — тест
  перестаёт быть хрупким к росту контента (338→339 уже ломал CI) и начинает
  ловить молчаливый пропуск def-файлов загрузчиком; игроку напрямую ничего не
  даёт, но защищает контентную петлю от тихой потери дефов. Сценарий вреда:
  без правки каждый новый def в data/** валил бы data_validate и блокировал
  контентные батчи. Альтернатива/упрощение: единый список каталогов и
  проверка равенства вместо магического пола.

нужность: средняя (для тестовой инфраструктуры — высокая; для игрока —
  нулевая, изменение чисто санитарное).

игровой цикл: не затрагивает; косвенно защищает шаги «добудь → построй» от
  регрессии данных, т.к. не даёт молча потерять def-файл.

баланс: не применимо; тестовый бюджет 250 мс сохранён.

фан: не применимо.

упростить: вместо дублирования kDefDirectories и магического 332 — сверять
  defs_checked с числом .json дефов по всем каталогам data/** (кроме schema)
  или с экспортируемым списком из валидатора.

выбросить: нечего; коммит минимальный (один файл теста).
```

## verdict

`approve`

## actions

1. Обновить `tasks/M46/testdata_fix.yaml:24` (`critic.report:
   tasks/reviews/M46-TESTDATA-01.6b79680.md`, `critic.verdict: approve`),
   строку `tasks/batches/m46-rework.md:26` и `tasks/board.md:418`, чтобы
   blocker `reviewer` по отсутствию собственного отчёта был закрыт по факту.
2. Завести follow-up (или закрыть в ближайшем тестовом батче) в
   `tests/data/validate/test_data_validator.cpp`: убрать дублирование
   `kDefDirectories` с `src/data/validate/validate_data.cpp::kDirectories`
   (единый источник/скан `data/**`) и заменить
   `kMinShippedDefs = 332u` на вычисляемое или документированное значение.
3. Переснять evidence после чистки: прогнать сборку с реальной
   перекомпиляцией (не «ninja: no work to do») и `ctest ... -V` (или запуск
   бинарника `data_validate_tests` напрямую), чтобы в логе было
   `data_validate: 339 defs, 0 errors, 0 warnings, 0 orphans`.

## evidence

- `tasks/evidence/M46-TESTDATA-01.worktree.build.log` — `rc: 0`, но хвост
  `ninja: no work to do`, т.е. лог не доказывает пересборку правки;
  тест всё равно прошёл на HEAD-содержимом файла.
- `tasks/evidence/M46-TESTDATA-01.worktree.test.log` — `ctest -R data_validate
  --output-on-failure`, `rc: 0`, `data_validate Passed 0.07 sec`; число 339
  в логе не напечатано, но следует из ассерта `defs_checked >= def_files` и
  `tasks/evidence/M46-DATA-01.worktree.data.log` (`data ok: 339 defs`).
- `tasks/reviews/M46-DATA-01.f7862a9.md` — контекст action 2 и подтверждение,
  что `6b79680` не входит в дифф `M46-DATA-01`.
- `tasks/reviews/batch-m46-rework.reviewer.md:11-25` — blocker по
  отсутствию отчёта critic; `:183-187` — контракты/схемы не менялись.
- Тесты/скрипты повторно не запускал: shell в сессии запрещён
  (`permission.rejected`), evidence зелёный и не противоречит HEAD-файлу
  `tests/data/validate/test_data_validator.cpp` (нет `338`, есть
  `count_shipped_def_files`, `kMinShippedDefs = 332u`, проверка
  `format_summary`).
