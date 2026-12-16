# Critic report — `M47-DATA-FOLLOWUP`

- task: `M47-DATA-FOLLOWUP`
- commit: `dcb66fe` (parent `b6539dd`; в HEAD `587f3be` уже есть)
- zone: `["data/**", "locales/**", "tests/data/validate/**"]`
- date: `2026-12-16`
- critic: `critic`

Дифф `dcb66fe`: 8 файлов, +74/−55 —
`data/creatures/fox.json`, `data/events/spring_flood.json`,
`data/machines/assembler.json`, `locales/{en,ru}.json`,
`tests/data/validate/test_data_validator.cpp` и 2 evidence-лога в
`tasks/evidence/` (обязательные артефакты DoD, не правка исходников).
Схемы `data/schema/**` не трогались.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | `fox.json` и `spring_flood.json` приведены к D-005: переработка/удаление или явный шаблон вне shipped-набора | выполнено | `data/creatures/fox.json`: убраны `trait:nocturnal`, `tag:predator`, `abilities:["climb"]`, второй attack `claw`; один укус ослаблен (contact 55→45, penetration 15→8, recover 6→7), добавлены `abilities:["swim"]`, gait swim=1.2 (`speed_m_s` [1.7,6,9,0.2,0,1.2]), `trait:scavenger`, `tag:skittish`, thirst 7→6. От рыси (`lynx.json`: carnivore, nocturnal, climb, latch+edge, vision 70/60) ниша отличается — дубль снят. `data/events/spring_flood.json`: `tag:seasonal` → `tag:hazard`, тексты en/ru «Flood»/«Паводок» + «after days of rain»/«после долгих дождей» — сезонность больше не обещается, схема не менялась. Оговорка: id/файл остался `spring_flood` (см. minor). |
| 2 | `data/machines/assembler.json` `allowed_skills` содержит `skill:farming` для `recipe:make_turnip_seeds`/`make_seed_packet` | выполнено | `assembler.json:31` — `skill:farming` добавлен; `data/skills/farming.json` существует, валидатор проверяет ссылки `allowed_skills` (`src/data/validate/data_validator.cpp:349-351`), evidence `data ok: 339 defs` rc 0. Оба рецепта объявляют `skill:farming` (grep `data/recipes/make_turnip_seeds.json:15`, `make_seed_packet.json:16`). |
| 3 | `data/items/ale.json` + `locales/{en,ru}.json`: текст согласован с 30 сутками (`spoilage_s` ~60 суток или текст «a month/месяц») | выполнено | Выбран текстовый вариант: `data/items/ale.json:15` `spoilage_s = 2592000` (= 30×86400, 30 суток), тексты `item.ale.desc` и `recipe.brew_ale.desc` в en/ru заменены на «keeps for a month» / «хранится месяц» (en:269,271; ru:269,271). `ale.json` трогать не требовалось — числа уже 30 суток. |
| 4 | `test_data_validator.cpp`: нет дубля `kDefDirectories` с `validate_data.cpp::kDirectories` и магической 332; схемы не менялись, ru/en паритет | выполнено | `test_data_validator.cpp:73-108`: `kMinShippedDefs=332` и `kDefDirectories` удалены, `count_shipped_def_files()` сканирует `data/**/*.json` кроме `data/schema`; `:170-173` — `CHECK(def_files > 0u)` и `CHECK(report.defs_checked == def_files)`. Evidence `validate-schemas: ok (19 схем, 339 примеров)` и `data_validate Passed 0.05 sec` на `build/tasks/M47-DATA-FOLLOWUP` — новая строгая проверка проходит на текущих 339. Правки `locales/{en,ru}.json` меняют только значения одних и тех же 5 ключей, ключи/порядок не изменены — паритет сохранён; `data/schema/**` в диффе отсутствует. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | `4` | Все пункты D-005 для данных закрыты: fox больше не клон рыси (другая ниша, способности/атаки/теги разведены), spring_flood переведён в несезонный `tag:hazard` с честным текстом, `skill:farming` в `assembler`, текст эля точно соответствует 30 суткам, тест убирает дубль списка и магическое число. Минус: id/файл `spring_flood` сохраняет «spring» при несезонной семантике; `trait:scavenger`/`abilities:["swim"]` у fox никем в `.cpp` не читаются (ниша задана только данными). |
| tests | `4` | Evidence зелёный: `validate-data` 339 defs rc 0, `validate-schemas` 19/339 rc 0, `ctest -R data_validate` passed 0.05 s на `build/tasks/M47-DATA-FOLLOWUP` — строгое `defs_checked == def_files` доказано на 339. `kDefDirectories`/332 в тесте отсутствуют. Минусы: нет лога сборки `data_validate_tests` в evidence (0.05 s ctest косвенно подтверждает пересборку); нет прогона `data_loc` в evidence (паритет проверен статически); новая функция считает `.json` в любом не-schema каталоге `data/`, а `error_code` итератора не покрывает бросающий `operator++`. |
| zone | `5` | 8 файлов: `data/{creatures/fox,events/spring_flood,machines/assembler}.json`, `locales/{en,ru}.json`, `tests/data/validate/test_data_validator.cpp`, 2 лога `tasks/evidence/` — всё в зоне (`tasks/evidence/**` санкционирован §2). `data/schema/**` и контракты не тронуты. |
| need | `4` | Закрывает три хвоста из D-005/ревью M46/M44: ложную «сезонность» паводка и клона рыси, латентную поломку `allowed_skills` для семенных рецептов при включении enforce, обещание «месяцев» при 30 сутках, магическую 332 и дубль списка каталогов. Механики для игрока не добавляет — это гигиена контента и тестов. |
| loop/balance | `4` | Шаги петли не меняет; укрепляет «построй/добудь» тем, что `make_turnip_seeds`/`make_seed_packet` с `skill:farming` легальны на `assembler` (сейчас валидатор проверяет только ссылки, enforce `allowed_skills` их бы заблокировал). Числа эля не менялись (180 ккал, 420 мл, 30 сут, стек 8) — эксплойта нет. Fox ослаблен, но нигде не заспавнен/не упомянут в `src/`; паводок вне петли до появления пикера событий. |
| ux/clarity | `4` | en/ru правки зеркальны: «a month/месяц» точно совпадает со сроком, «Flood/Паводок» с дождями не врёт про сезон, описание fox теперь соответствует данным (swim, scavenger, skittish, без «ночного охотника»). Минусы: `name_key`/id `event.spring_flood` при названии «Flood»; desc fox упоминает речные берега, хотя поля обитания/биома у существа нет (флейвор). |

## code

```text
[blocker] нет.

[major] tasks/M47/data_followup.yaml — `state: draft`, нет полей `evidence:`
  и `critic:` (ни verdict/report), т.е. `validate-tasks.sh --strict` задачу не
  закроет. Это шаг оркестратора, не кодера: добавить
  `evidence: [tasks/evidence/M47-DATA-FOLLOWUP.worktree.data.log,
  tasks/evidence/M47-DATA-FOLLOWUP.worktree.test.log]`, `state: review`/`done`,
  `critic: {required: true, verdict: approve, report:
  "tasks/reviews/M47-DATA-FOLLOWUP.dcb66fe.md"}` и обновить строку на доске.
  Не блокер для диффа: сам код/данные и логи в порядке, major закрывается
  оркестратором при обновлении задачи.

[minor] tests/data/validate/test_data_validator.cpp:77-108 — новая
  `count_shipped_def_files()` считает `.json` в любом верхнеуровневом каталоге
  `data/` кроме `schema`, а `validate_data()` сканирует только 17 каталогов
  `kDirectories` (def_loader.cpp:38-48). Сейчас множества совпадают (17 = 17
  каталогов), и это намеренно ловит новый каталог дефов. Но если в `data/`
  появится любой не-def JSON-каталог (например `data/notes/`, `data/locales/`,
  `data/examples/`), тест упадёт на `defs_checked == def_files` без подсказки,
  какой каталог лишний. Плюс `error_code` в итераторах (строки 79,95) почти не
  работает: range-for вызывает бросающий `operator++()`, поэтому `if (error)
  break` — мёртвая ветка, а сбой чтения каталога кинет исключение. Лучше
  сравнивать с каталогами валидатора (экспортировать список в заголовок) и
  отдельным `CHECK` на «неизвестный каталог data/<name>» с именем в сообщении,
  либо явно перечислять разрешённые не-def каталоги.

[minor] data/events/spring_flood.json:3 + locales/{en,ru}.json:282-283 —
  событие больше не сезонное («Flood»/«Паводок», после дождей, `tag:hazard`),
  но id/имя файла и `name_key` остались `event.spring_flood`. Через полгода
  по id легко вернуть `tag:seasonal` (именно так он и появился). Переименовать
  в `event:flood`/`flood.json` + ключи `event.flood*` в ru/en (ссылок на
  `event:spring_flood` в `src/`/`tests/` нет) или хотя бы зафиксировать
  в DECISIONS, что имя историческое, а сезонность намеренно снята.

[minor] data/creatures/fox.json:36-38 — переработка чисто контентная:
  `trait:scavenger` не читает ни один `.cpp` (как и у `raven`),
  `abilities:["swim"]` только валидируется парсером, привязки к биому/реке у
  существа нет. Ниша «падальщик с речных берегов» пока живёт только в desc;
  это нормально для content-follow-up, но не считать, что fox получил
  игровое поведение.

[minor] tasks/evidence/M47-DATA-FOLLOWUP.worktree.test.log — в evidence нет
  лога сборки `data_validate_tests` (yaml `checks.build`), только data- и
  test-логи; `ctest ... data_validate` на `build/tasks/M47-DATA-FOLLOWUP`
  косвенно подтверждает, что бинарь с новой проверкой собран, но явного rc
  сборки нет. Также нет прогона `data_loc` в evidence: паритет ru/en
  подтверждён статически (изменены только значения 5 общих ключей, набор
  ключей и порядок не менялись).

зона: ok — только data/** (3 файла), locales/{en,ru}.json,
  tests/data/validate/test_data_validator.cpp и 2 лога в tasks/evidence/;
  data/schema/** и контракты не тронуты.
тесты: ok (по evidence) — validate-data 339 defs rc 0, validate-schemas
  19/339 rc 0, ctest -R data_validate passed 0.05 s; новая строгая проверка
  `defs_checked == def_files` проходит на текущем дереве. Не хватает лога
  сборки теста и прогона локального теста паритета ключей в evidence этой
  задачи; см. minor про обработку ошибок и не-def каталоги.
риски:
  - появление любого не-def JSON-каталога под data/ (notes/locales/examples)
    уронит тест на `defs_checked == def_files` без указания каталога;
  - id `event:spring_flood` при появлении сезонного поля в схеме спровоцирует
    возврат `tag:seasonal` по имени, а не по решению;
  - `trait:scavenger`/`swim` у fox не имеют runtime-потребителя: если позже
    появится система падали/складов, поведение fox придётся задавать кодом;
  - `defs_checked == def_files` предполагает «один файл — один def»; если
    загрузчик когда-нибудь научится грузить несколько def из файла, тест
    упадёт (сейчас инвариант держится def_loader.cpp).
```

## design

```text
[minor] Переработка fox не даёт игроку нового решения: `trait:scavenger`
  никем не читается, у существа нет спавнера/биома, так что «падальщик с
  речных берегов» — это честный текст и снятый дубль рыси, а не новая
  активность. Ценность: из shipped-данных ушёл второй ночной хищник-клон.
  Если падальщик когда-нибудь станет механикой (порча в бесхозных складах/
  туши), это должна быть отдельная система, а не ещё один desc.

[minor] spring_flood теперь честно несезонный («Паводок» после дождей,
  `tag:hazard`), но `EventDef` по-прежнему не потребляется ни одной системой
  (`src/`: только registry/validator/loader; пикера событий нет) — игрок
  событие не увидит. Это принятая отложенность по D-005, не регрессия; не
  возвращать `tag:seasonal` до появления сезонного поля в схеме и пикера.

[minor] Эль: числа не менялись (30 суток, 180 ккал, 420 мл, стек 8), тексты
  теперь однозначно «a month/месяц» — обещание и срок совпадают. Открытый
  пункт прошлых ревью (tag:alcohol без мысли/эффекта настроения) остаётся
  задачей будущей механики, не этого диффа.

нужность: средняя — закрывает три хвоста D-005 и убирает ложные обещания
  (сезонный паводок, дубль рыси, «месяцы» у эля) плюс хрупкость теста; новых
  механик и решений игрока не добавляет.
игровой цикл: ничего не добавляет; укрепляет «построй/добудь» тем, что
  `skill:farming` легален на assembler для семенных рецептов; fox и паводок
  вне петли до появления потребителей.
баланс: чисел, влияющих на игрока, не тронуто (эль тот же; fox ослаблен, но
  нигде не заспавнен), эксплойтов/тупиков нет; fox всё ещё `tag:game`, т.е.
  как дичь не хуже прочих.
фан: новых решений в минуту нет — это data-hygiene; выигрыш в честности мира
  (нет фантомного «весеннего» события, нет второго ночного хищника-близнеца).
упростить: дифф уже минимален (3 data + 4 locale + 1 test); единственное
  упрощение — не сканировать «все каталоги» в тесте, а взять список каталогов
  у валидатора и отдельно ругаться на неизвестный каталог.
выбросить: нечего; интеграция events-пикера и поведения падальщика — будущие
  механики, не часть этого диффа.
```

## verdict

`approve`

(major про `tasks/M47/data_followup.yaml` — оркестраторский шаг: добавить
`evidence`/`state`/`critic`, после чего `--strict` закрывает задачу. Блокеров в
коде и дизайне нет.)

## actions

1. Оркестратору обновить `tasks/M47/data_followup.yaml`: добавить
   `evidence: [tasks/evidence/M47-DATA-FOLLOWUP.worktree.data.log,
   tasks/evidence/M47-DATA-FOLLOWUP.worktree.test.log]`, `state: review`/`done`,
   `critic: {required: true, verdict: approve, report:
   "tasks/reviews/M47-DATA-FOLLOWUP.dcb66fe.md"}` и отметить задачу на доске
   `tasks/board.md:435`.
2. В `tests/data/validate/test_data_validator.cpp`: использовать список
   каталогов дефов из валидатора (экспортировать `kDirectories` в заголовок
   или вынести общий список) и добавить отдельный `CHECK` на неизвестный
   каталог `data/<name>` с его именем в сообщении, вместо молчаливого
   сканирования всех не-schema каталогов; убрать мёртвую проверку `if (error)
   break` (или перейти на `directory_iterator::increment(ec)`). Заодно
   положить в evidence лог сборки `data_validate_tests` и прогон `ctest -R
   data_loc`.
3. Переименовать `event:spring_flood`/`data/events/spring_flood.json` и ключи
   `event.spring_flood*` в `event:flood`/`flood.json`/`event.flood*` в ru/en
   (ссылок на id в `src/`/`tests/` нет) — либо записать в
   `docs/design/DECISIONS.md` (новая запись/дополнение к D-005), что оба
   дефа намеренно переработаны, а не удалены: fox → падальщик с `swim` и
   `trait:scavenger`, spring_flood → несезонный `tag:hazard`, сезонный тег не
   возвращать до появления поля сезона в схеме и пикера событий.

## evidence

- `tasks/evidence/M47-DATA-FOLLOWUP.worktree.data.log` — `./scripts/validate-data.sh`,
  `rc: 0`, `data ok: 339 defs` (прочитан, не перезапускался).
- `tasks/evidence/M47-DATA-FOLLOWUP.worktree.test.log` — `python3
  scripts/validate-schemas.py && ctest --test-dir build/tasks/M47-DATA-FOLLOWUP
  -R data_validate --output-on-failure`, `rc: 0`, `validate-schemas: ok (19
  схем, 339 примеров)`, `data_validate Passed 0.05 sec` (прочитан, не
  перезапускался; подтверждает, что строгое `defs_checked == def_files`
  проходит на 339).
- `git show dcb66fe` / `git diff --stat dcb66fe^..dcb66fe` — дифф 8 файлов
  (+74/−55), сверка с зоной и отсутствием `data/schema/**`.
- `git log --oneline -6` — `dcb66fe` в истории до HEAD `587f3be`.
- `data/creatures/{fox,lynx,raven}.json`, `data/events/{spring_flood,fire}.json`,
  `data/machines/assembler.json`, `data/items/ale.json`,
  `data/skills/farming.json` — статическая сверка ниши/тегов/чисел.
- `data/schema/{creature,event}.schema.json` — `abilities`/`swim`, `traits`
  pattern, `tags` pattern и отсутствие сезонного поля у event (схема не
  менялась).
- `src/data/validate/validate_data.cpp:33-56`, `src/data/loader/def_loader.cpp:38-48,120-146`,
  `src/data/validate/data_validator.cpp:349-351`, `src/data/loader/parse_actors.cpp:408-416` —
  сверка списка каталогов (17), проверки ссылок `allowed_skills`, того, что
  `abilities`/`traits` только валидируются, а не исполняются.
- `locales/{en,ru}.json:269,271,282-283,294-295` — зеркальные значения 5
  ключей, паритет набора ключей сохранён.
- `docs/design/DECISIONS.md` D-005, D-018 — сверка формулировок принятых
  решений; `docs/STATUS.md:335-345` — список follow-up M47.
- `tasks/M47/data_followup.yaml` — acceptance/zone/goal; поля `evidence`/
  `critic`/`state` отсутствуют (major, оркестратору).
