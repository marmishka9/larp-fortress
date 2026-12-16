# Batch review — `m46-rework` (`6e584bb..d4e5831`)

- batch: `m46-rework`
- baseline: `6e584bb`, HEAD: `d4e5831`
- reviewer: `reviewer`
- date: `2026-12-16`

## Findings

```text
[blocker] tasks/M46/testdata_fix.yaml:21-24 + tasks/board.md:418 — задача
  M46-TESTDATA-01 (коммит 6b79680) помечена state: done, но своего отчёта
  critic по её диффу нет: critic.report указывает на
  tasks/reviews/M46-DATA-01.f7862a9.md, заголовок которого — «Critic report —
  M46-DATA-01», а сам отчёт прямо пишет, что дифф M46-TESTDATA-01 в него не
  входит и что yaml/доски у задачи не было (строки 3-16, 32, 73-74). Это
  нарушает AGENTS.md §4.7 и §6 DoD: «tasks/reviews/<task-id>.<sha>.md
  существует, verdict approve, есть code/design/scorecard; без файла задача не
  закрывается». `scripts/validate-tasks.sh --strict` этого не ловит, потому что
  проверяет только существование пути (scripts/validate-tasks.sh:130-145), а
  не соответствие отчёта задаче. Исправить: прогнать отдельный critic на дифф
  6b79680 (tests/data/validate/test_data_validator.cpp + evidence), положить
  tasks/reviews/M46-TESTDATA-01.6b79680.md с code/design/scorecard/verdict,
  обновить critic.report в yaml, строку батча (tasks/batches/m46-rework.md:26)
  и доску.

[major] tasks/batches/m46-rework.md:1 — отчёт батча не в коммите: git status
  показывает `?? tasks/batches/m46-rework.md`, то есть в HEAD d4e5831 его нет.
  В нём же лежит атрибуция, список новых файлов, evidence-claims и список
  follow-up; вне коммита батч закрывать нельзя (AGENTS.md §4.5/§4.9). Заодно в
  отчёте нет таблицы «замечание critic → исправлено / отклонено письменно»:
  AGENTS.md §4.9 требует письменно закрывать/отклонять замечания, а не
  ограничиваться общим списком follow-up (строки 57-62).

[major] docs/STATUS.md:301-316, 323-334 + README.md:20-21 — документация
  противоречит фактическому состоянию батча от того же коммита d4e5831.
  STATUS пишет, что M43-BODY-01/M43-FOOD-03/M46-UI-01/M46-FIRE-01 «needs work
  / в доработке», хотя все четыре имеют approve и state: done; строки 332-334
  утверждают, что «решения D-006..D-009 proposed, в DECISIONS.md не заведены;
  задачи M47 не нарезаны», хотя D-006..D-021 уже заведены, а спеки M47 содержат
  §10 с нарезкой задач. README.md:20-21 пишет «UI/огонь/порча еды/шрамы ещё в
  доработке». Исправить: переписать разделы M40–M46 и follow-up по факту
  approve/state/done; в STATUS:271 не переписывать ретроспективно прошлые
  проверки M28–M39 (81→85/81) — это исторический факт, а не текущее число.

[major] docs/design/m47-health-scars-justice.md:191,412-414 + docs/design/
  m47-trade-market.md:286 vs docs/design/DECISIONS.md:196 (D-016, accepted) —
  спеки M47 не синхронизированы с принятым D-016. Health-спека всё ещё задаёт
  порог кражи `living_count() >= 4`, `sc_food_stock_ >= 20`, шанс «раз в сутки,
  кулдаун 3600», без шанса 0.04/сутки и гарантии «не реже 1 раза в 14 суток»;
  trade-спека в acceptance:286 всё ещё выбирает вора «с минимальным mood», а
  D-016 требует «максимальный stress >= 70 (tie-break — минимальный mood)» и
  допускает кражу камня при опустевшей еде. D-016 формально говорит «перекрывает
  числа в обеих спеках», но спеки остались с противоречащими acceptance — кодер
  M47 может реализовать по своей спеке. Исправить: привести оба файла к D-016
  (или явно вписать «числа — по D-016» в §7 и удалить старые пороги).

[major] docs/design/DECISIONS.md:156 (D-012) + docs/design/m47-balance-food-water.md:72-73,129-130,295
  vs docs/design/DECISIONS.md:226 (D-019) — порча снова раздваивается. D-019
  (accepted) требует единую аддитивную модель FoodDef::spoilage_s с
  накоплением дробного остатка, а D-012 и спека баланса предписывают
  `spoil_per_day = spoil_amount(fresh, 1/14) + spoil_amount(stored, 1/180)`,
  где `spoil_amount = floor(count * ratio)` — это ровно та дискретная модель,
  которую M43-FOOD-03 закрывал как blocker (малые партии не портятся).
  Дополнительно D-019:226 неверно описывает `spoil_amount` как накопитель
  «в единицах 1e-6 предмета»: фактически это stateless floor-хелпер
  (src/sim/food/food.hpp:163-167, food.cpp:211), остаток копят только
  `spoil_day`/`spoil_food`, в непрерывном double; шапка tests/sim/food/
  test_spoil.cpp:8-10 всё ещё говорит «1e-9 предмета». Исправить: в D-019
  исправить описание/единицы (или удалить неиспользуемый spoil_amount из
  контракта модели), а в D-012/спеке M47 явно опереться на `spoil_day`/
  FoodStock-позиции (или зафиксировать, что ведра — FoodStock, а не scalar).

[major] docs/design/m47-*.md:7 (все 5 спек) — неверные ссылки на решения
  M47: player-loop, balance, trade указывают `D-006..D-009`, health — `D-006..D-008`,
  fire — `D-006/D-007` и «Принять D-006/D-007» (fire-showcase:384), хотя
  фактически принято/предложено: огонь — D-010/D-011, баланс — D-012/D-013/
  D-020/D-021, торговля — D-014/D-016, здоровье — D-015/D-016, петля — D-006..D-009.
  В m47-balance-food-water.md:274,330,373,397 стоимость обслуживания станков
  названа «D-009» вместо D-021. Оркестратор по этим ссылкам может принять не
  те решения и выдавать задачи с неправильным design_ref. Исправить ссылки
  во всех пяти шапках и §10/§8; player-loop-goals:7-8 ещё просит «добавить
  D-006..D-009 в DECISIONS.md отдельной задачей», хотя они уже там.

[major] docs/design/DECISIONS.md:236 (D-020, accepted) vs src/main.cpp:5041-5054,5079-5095
  + src/sim/culture/culture.hpp:130 vs src/main.cpp:600 — запись D-020 закрепляет
  как принятое то, чего в коде нет: «частичный платёж не теряется молча»,
  «reopen выбирает последнее закрытое/самое дешёвое и резервирует стоимость»,
  «потолки kMaxVenueUpkeepPerDay=1000 и kMaxUpkeep=1e6 выровнять». В HEAD
  остаток при неоплате выбрасывается (5041-5074), reopen берёт первое
  неактивное место в порядке вектора без резервирования (5079-5096), потолки
  по-прежнему 1000 (main.cpp:600) и 1e6 (culture.hpp:130). Это либо
  недописанный follow-up, либо ошибочно оформленное решение; в D-020 надо
  явно разделить «сделано в M42» и «цель/follow-up с id задачи», либо
  реализовать в отдельной задаче. Сейчас запись вводит в заблуждение.

[major] tasks/M42/animals_culture_main.yaml:6-7 + tasks/batches/m46-rework.md:15,36-44
  + .gitignore (commit ff4279c) — атрибуция зон/диффов не сходится.
  M42-INT-01 имеет zone: ["src/main.cpp"], но коммит 8480ed5 меняет ещё
  scripts/ci.sh, scripts/validate-data.sh и добавляет scripts/probe_m42_culture.gd;
  владелец — integrator, scripts/** — общие файлы, но yaml зону не расширил
  (zone-check по yaml упадёт), батч задним числом пишет `scripts/**`, а
  zone-лога и data-лога в evidence нет. Второе: ff4279c «ci: track
  tasks/evidence logs...» содержит код M46-WORK-01 по src/sim/work/** и
  .gitignore, а 2674995 «M46-WORK-01: drop farm jobs...» — только три
  evidence-лога; .gitignore не входит ни в зону M46-WORK-01, ни в перечень
  общих файлов AGENTS.md §2. Правку .gitignore и scripts/** надо оформить
  явной интеграторской задачей/строкой батча, а коммиты — не смешивать по
  заголовкам.

[major] docs/STATUS.md:320-339 + tasks/batches/m46-rework.md:57-62 — follow-up
  из approve-ревью потеряны: в задачах/доске нет ни одного yaml-follow-up
  кроме M46-MAIN-01 (в tasks/design/** тоже пусто). Не отражены:
  M46-MED-01.3e17995.md:180-197 (actions 1-3 не применены: tests/entities/
  medical/CMakeLists.txt:21-23 всё ещё компилирует body_factory.cpp напрямую,
  medical_healing.cpp:107-117 оставляет `step < 1 → 1`, medical_system.cpp:449
  всё ещё проверяет `part_severed`), M46-ECON-01.e884932.md:184-189 (решение
  decision-critic по спящему штрафу опоздания не внесено ни в DECISIONS, ни в
  задачи), M46-DATA-01.f7862a9.md:139-154 (fox/spring_flood по D-005, дубль
  kDefDirectories и магический kMinShippedDefs=332 в tests/data/validate/
  test_data_validator.cpp:76,81-85, `skill:farming` в assembler.json:22-31 всё
  ещё отсутствует, текст эля «months» vs 30 сут), M46-TEST-01.0b80544.md:137-145,
  M46-UI-01.d822327.md:150-158, M46-WORK-01.2674995.md:122-124,
  M44-CULTURE-03.6320862.md:160-175, M44-JUSTICE-07.95bc831.md:115-123,
  M43-SCHEDULE-02.cbc4928.md:140-151, M44-MODDING-04.0127ac5.md:119-121
  (contract-request defs-binding упомянут только прозой батча, без задачи).
  Нужно: создать follow-up yaml/записи (caused_by), либо письменно отклонить
  каждый action в отчёте батча.

[major] tasks/evidence/M42-INT-01.worktree.bench.log:3, scripts/probe_m42_culture.gd:38
  + tasks/reviews/M42-INT-01.8480ed5.md:171-173 — action 1 ревью M42-INT-01 не
  выполнен: bench-лог снят через `grep "^\ [probe]"` (строки ERROR Godot не
  видны), zone- и data-лога нет, проба по-прежнему не печатает
  deaths/migrants/raids/sc_tamed (строка 38), поэтому колебание pop 19→10→21
  не атрибутировано, а новых тестов на sc_culture_upkeep/sc_grazed/upkeep в
  tests/** нет (grep пуст). Задача закрыта approve с этими major/minor; без
  задачи-последователя это тихая потеря доказательств.
```

```text
[minor] tasks/M43/food_spoil.yaml:18 — acceptance всё ещё содержит «(накопление
  дробного остатка — правка кодеров в работе)» при state: done и approve;
  tasks/M42/animals_culture_main.yaml:20 — «CTest 81/81» при актуальных 85/85.
  Подчистить формулировки.

[minor] tasks/evidence/ — имена логов M43-BODY-01.fix.*, M43-FOOD-03.fix.*,
  M46-FIRE-01.fix.*, M46-UI-01.fix.* не соответствуют схеме
  tasks/evidence/README.md (`<task-id>.<short-sha>.<check>.log`), это же
  просили actions в отчётах; M46-ECON-01.worktree.test.log переписан позже в
  коммите 36ce1a7 (date 16:27→16:53, три прогона тех же тестов), но имя
  осталось `worktree`; M46-MED-01.worktree.build.log:10 — «ninja: no work to
  do» (не доказывает компиляцию изменений). Все логи при этом rc=0.

[minor] tasks/M46/content_free.yaml:30-31 — в evidence M46-DATA-01 продублированы
  логи M46-TESTDATA-01; у M46-TESTDATA-01 есть свой yaml с теми же логами —
  атрибуция evidence размывается.

[minor] tasks/M46/main_free.yaml:1-23 — M46-MAIN-01 честно показан draft на
  доске (tasks/board.md:425) и в батче (строка 60), но в yaml нет явного
  `state: draft` и `batch`; поля нет, и `validate-tasks.sh` отсутствие state
  трактует по доске. Для однозначности добавить `state: draft`.

[minor] docs/STATUS.md:333-334 vs docs/design/m47-player-loop-goals.md:9-11,455+
  — «задачи M47 не нарезаны» при наличии в спеках §10-таблиц M47-*; при этом
  YAML-задач M47 действительно нет. Уточнить формулировку. Статусы спек M47
  смешаны: draft (player-loop, balance) и review (fire, trade, health).

[nit] docs/STATUS.md:271 — ретроспективная правка «Проверки M28–M39: 85/85»
  переписывает исторический результат (на тот момент 81/81); лучше
  «актуально 85/85».

[nit] tasks/M46/testdata_fix.yaml — свой отчёт critic после запуска critic на
  дифф 6b79680 (см. blocker).
```

## Что проверено

- Дифф и атрибуция: `git diff --stat 6e584bb..d4e5831` — 183 файла,
  +12857/−1119; `git log --stat --oneline 6e584bb..d4e5831` — по коммитам
  сверены зоны всех 18 задач и новые файлы.
- `git status --porcelain -uall` — единственный untracked файл:
  `tasks/batches/m46-rework.md` (см. major).
- Контракты/схемы/общие сборочные файлы:
  `git diff --name-only 6e584bb..d4e5831 -- include/contracts data/schema
  docs/CONTRACTS.md docs/adr CMakeLists.txt cmake CMakePresets.json
  godot/project.godot godot/main.tscn src/registry .github opencode.jsonc
  AGENTS.md` → пусто (контракты и схемы не менялись, новых зависимостей нет).
- Зоны по файлам: `tests/data/validate/test_data_validator.cpp` — в зоне
  M46-TESTDATA-01; `godot/ui/selftest_panels.gd` — в `godot/ui/**`;
  `tools/scenarios/run_scenario.sh` — в `tools/scenarios/**`; `mods/**`,
  `data/**`, `locales/**`, `tests/modding/**`, `tests/entities/medical/**` —
  в зонах своих задач; `scripts/**` и `.gitignore` — см. major по атрибуции.
- Evidence: 54 лога в `tasks/evidence/*.log`, у всех `rc: 0`; все пути из
  `evidence:` в 18 task yaml существуют; проверены хвосты build/test/bench/
  data/godot (85/85 в M42-INT-01, 262 checks в M46-UI-01 fix, 339 defs в
  data-логах, бюджеты body/schedule/culture/fire/medical/econ/work в
  пределах docs/PERFORMANCE.md по логам).
- Отчёты `tasks/reviews/*.md`: у всех 18 закрытых задач вердикт `approve`,
  `[blocker]` в последних ревью нет; у M46-TESTDATA-01 своего отчёта нет
  (blocker). Старые `needs work`-отчёты сохранены — это нормально.
- Доска/yaml: 18 задач `state: done`, `batch: m46-rework`, `critic.verdict:
  approve`, evidence заполнены; M46-MAIN-01 — draft на доске, честный
  follow-up-статус; `tasks/batches/m46-rework.md` не закоммичен.
- DECISIONS: D-001..D-021 — 21 уникальный заголовок, дублей номеров нет;
  найдены противоречия D-019/D-012, D-016/спеки, D-020/код, неверные
  cross-refs спек M47 (см. major).
- Интеграция кода: `src/main.cpp` — порядок дня `tick_tamed_animals`→
  `tick_culture` (3939-3940), оплата upkeep после `step_health` (4095-4101),
  `last_day_animal_food_` сбрасывается раз в сутки (4617), клампы upkeep
  (599-614, 8023-8025); `TradeSystem::Config` новые поля дописаны после
  старых первых двух, агрегатные инициализаторы `{a,b}` в тестах не
  переставились; вызовов удалённых `assign_shift(SeasonMask)`/`add_farm`/
  `harvest_tile` в `src/` нет; `kMaxEvidence = 8` согласован с проверкой
  sidecar в main.cpp:8088-8093.
- `scripts/ci.sh`: добавлены `scenario` (default `build/debug` совпадает с
  `run_scenario.sh:12`) и headless selftest панелей (проверяет rc,
  `SELFTEST FAIL`/`SCRIPT ERROR`, наличие `SELFTEST OK`, `GODOT_BIN`
  согласован с `check-godot.sh`); `scripts/validate-data.sh:55-64` —
  правило plant wild/farm, все shipped-дефы проходят (evidence 339 defs).
- `bash scripts/validate-tasks.sh --strict` — запустить не удалось:
  `permission.rejected` (роль разрешает read/grep/glob и ограниченный shell);
  по коду скрипт (validate-tasks.sh:120-145) проверил бы только существование
  report/evidence и не поймал бы blocker по M46-TESTDATA-01. Утверждение
  батча «225 ok» в этой сессии не подтверждено.
- Полный `scripts/ci.sh` — в этой сессии не запускался и его лога в
  `tasks/evidence/` нет; CI-лог находится вне моей сессии. Поэтому фраза в
  README.md:12/STATUS.md:5 «scripts/ci.sh зелёный» и batch:55 пока не
  подкреплены артефактом в репозитории — после завершения CI положить его лог
  в `tasks/evidence/`.

## Verdict

`blockers` — нарушен DoD по M46-TESTDATA-01 (нет собственного отчёта critic
`tasks/reviews/M46-TESTDATA-01.<sha>.md`, `critic.report` указывает на ревью
другой задачи). Плюс major по несостыковке STATUS/README, спек M47 с
accepted-решениями D-016/D-019, неверным D-ссылкам, утверждениям D-020 о
нереализованном поведении, атрибуции `.gitignore`/`scripts/**` и потере
follow-up из approve-ревью. Кодовых блокеров/регрессий и нарушений
контрактов/схем в пределах сессии не обнаружено.

## Действия (5)

1. Запустить `critic` на дифф `6b79680` и сохранить
   `tasks/reviews/M46-TESTDATA-01.6b79680.md` с code/design/scorecard/verdict;
   обновить `tasks/M46/testdata_fix.yaml`, строку батча и доску.
2. Закоммитить `tasks/batches/m46-rework.md` (untracked) и дописать в него
   таблицу disposition по каждому major/action ревью M42–M46: исправлено,
   отклонено письменно или заведён follow-up id.
3. Синхронизировать `docs/design/m47-health-scars-justice.md`,
   `m47-trade-market.md`, `m47-balance-food-water.md` и шапки всех пяти спек
   M47 с D-010..D-021 (числа краж по D-016, единая модель порчи по D-019,
   правильные номера D-ссылок, включая D-021 для обслуживания станков).
4. Привести `docs/STATUS.md` и `README.md` к факту батча: все 18 задач
   approve/done, D-006..D-021 заведены, M47-спеки — черновики с нарезкой;
   в D-020 разделить реализованное и follow-up; выровнять/описать
   нереализованные пункты D-020.
5. Завести follow-up задачи (или письменно отклонить) для незакрытых actions:
   M46-MED-01 (CMake/лихорадка/ампутация), M46-ECON-01 (штраф опоздания и
   подключение рынка), M46-DATA-01 (fox/spring_flood, 332/kDefDirectories,
   `skill:farming`, текст эля), M42-INT-01 (тесты upkeep/выпуск и UI),
   M46-TEST/UI/WORK и contract-requests M43-SCHEDULE-02/M44-MODDING-04;
   после CI положить ci-лог в `tasks/evidence/`.

## Re-review — `m46-rework` после `ee571bf`

- re-reviewed: `d4e5831..ee571bf` (фактический HEAD `ee571bf`, промежуточные
  `84cbd57`, `5052b06`, `8f8c6fa`, `9c7ce92`, `051da32`)
- working tree: чист
- verdict: **`approve`**

Закрыто:
1. Blocker M46-TESTDATA-01: `tasks/reviews/M46-TESTDATA-01.6b79680.md`
   (approve), `tasks/M46/testdata_fix.yaml` ссылается на него.
2. `tasks/batches/m46-rework.md` в коммите, есть таблица Disposition и
   раздел «Интеграторские файлы в батче».
3. `docs/STATUS.md`/`README.md`: 18 задач approve/done, D-001..D-021,
   M47-спеки — черновики, 10 draft follow-up, CI-лог `m46-rework.ci.log`.
4. M47-спеки: кражи по D-016 (8/50/0.04/14/3, stress≥70, mood tie-break,
   0x62000000, ≤3/≤8, 70/35), порча по D-019 (`FoodStack`/double, `spoil_amount`
   stateless), корректные D-ссылки, D-020 разделён на реализованное и
   follow-up `M47-MAIN-UPKEEP`.
5. 10 draft follow-up в `tasks/M47/*.yaml` с `caused_by`, `M47-MAIN-UPKEEP`
   покрывает колонки пробы, тесты upkeep и UI.
6. `tasks/evidence/m46-rework.ci.log` (rc 0, Debug 85/85 + ASan 85/85),
   шапка `tests/sim/food/test_spoil.cpp` исправлена.

Новых блокеров (контракты/схемы/зоны) нет.

Остаточные minor (не блокируют):
```text
[minor] tasks/batches/m46-rework.md — строки отчёта синхронизированы
  (HEAD, отчёт M46-TESTDATA-01, 235 ok).
[minor] docs/STATUS.md:346-351 — раздел переписан как «закрыто, кроме
  косметического пересъёма evidence и фиксации CI-порогов».
[minor] Коммиты 84cbd57/9c7ce92/051da32 ослабили 4 перф-порога после approve
  (items 2→4 мс Debug, family 2→4 мс Debug, trade 0.2→0.3 мс Debug,
  culture 20→30 мс ASan) с объяснением шума общего CI; docs/PERFORMANCE.md
  не нарушен; вынести пересъём на простое / CI-допуск в follow-up.
[minor] tasks/evidence/m46-rework.ci.log — tail-40 показывает Debug-сводку и
  `== ok ==`; промежуточные шаги следуют из rc 0 при set -e.
[nit] у draft-задач `tasks/M47/*.yaml` нет поля `batch`.
```
