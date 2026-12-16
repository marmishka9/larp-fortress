# Critic report — `M46-DATA-01`

- task: `M46-DATA-01`
- commit: `6923d4e..f7862a9` (правка задачи — `f7862a9`; тестовая правка вынесена отдельным коммитом `6b79680`)
- zone: `data/**`, `locales/**`
- date: `2026-12-16`
- critic: `critic`

Повторное ревью после `needs work` (`tasks/reviews/M46-DATA-01.e22408e.md`).
Дифф `f7862a9`: 8 файлов, +40/−9: `data/items/ale.json`,
`data/machines/assembler.json`, `data/plants/hops.json`,
`data/recipes/brew_ale.json`, `locales/{en,ru}.json` и 2 evidence-лога в
`tasks/evidence/`. `tasks/evidence/*.log` — обязательные артефакты DoD, не
правка исходников. Правка `tests/data/validate/test_data_validator.cpp` из
прошлого ревью в этот дифф не входит: она вынесена в отдельный коммит
`6b79680` (`M46-TESTDATA-01`), где убран хардкод `338`.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | новые defs reachable, 0 warnings/orphans | выполнено | `data/plants/hops.json:16` теперь `["tag:herb","tag:brew","tag:wild"]` — правило `scripts/validate-data.sh:55-64` (plant обязан иметь `tag:wild` или `tag:farm`) проходит; `validate-data.sh` → `data ok: 339 defs` rc 0 (`tasks/evidence/M46-DATA-01.worktree.data.log`). 0 warnings/orphans подтверждает `ctest -R data_validate` rc 0 (0.07 s, `tasks/evidence/M46-TESTDATA-01.worktree.test.log`): тест на 339 дефах проверяет `errors.empty()`, `orphans.empty()`, `warnings.empty()`. Оговорка: `creature:fox`/`event:spring_flood` по-прежнему не имеют runtime-потребителя, это отложено решением D-005, не регрессия этого диффа. |
| 2 | ru/en паритет | выполнено | В `locales/en.json` и `locales/ru.json` одинаковые вставки и правки: `recipe.make_turnip_seeds(.desc)` (строка 230), обновлённые `item.ale.desc`/`recipe.brew_ale.desc`, `machine.assembler(.desc)` и `item.grain(.desc)` в конце файлов (строки 360-363). Сверял диффы обоих файлов и grep по ключам; существующий `tests/data/loc/test_locale_table.cpp:308` проверяет `keys("ru") == keys("en")`, фикстуры `fixtures/shipped` новых ключей не содержат, конфликта нет. |
| 3 | схемы не менялись | выполнено | В `f7862a9` и `6b79680` нет `data/schema/**` и контрактов. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | `4` | Все три содержательных замечания прошлого ревью закрыты: хмель дикий и достижим, `spoilage_s = 2592000`, `heat_required_k = 373`, `skill:brewing` в `assembler.allowed_skills`, тексты эля согласованы с числами. Минус: 30 суток в `spoilage_s` против «keeps for months / месяцами» во множественном числе; `tag:alcohol` кодом всё ещё не читается. |
| tests | `4` | Evidence есть, `rc 0`, выводы согласуются с деревом: 339 дефов, 19 схем/339 примеров. Хардкод `338` заменён в `6b79680` на проверку `defs_checked >= kMinShippedDefs` + сверку с числом def-файлов по каталогам; прошедший `data_validate` на 339 дефах доказывает, что старый ассерт `== 338` уже не выполняется. Минусы: собственные логи задачи не содержат `ctest` локалей (паритет подтверждён статически), `kMinShippedDefs = 332u` остался магическим числом, список `kDefDirectories` дублирует `validate_data.cpp::kDirectories`. |
| zone | `4` | Собственный дифф `f7862a9` чист: `data/**` + `locales/**`. Правка `tests/data/validate/test_data_validator.cpp` не входит в дифф задачи — вынесена в `6b79680`, что снимает прошлый zone-блокер. Минус процесса: коммит атрибутирован задаче `M46-TESTDATA-01`, которой нет ни в `tasks/M46/*.yaml`, ни в `tasks/batches/m46.md` (есть только evidence-логи). |
| need | `4` | Пивная цепочка теперь живая: `plant:hops` собирается как дикий, `item:hops` → `recipe:brew_ale` (единственный рецепт на `skill:brewing`) → `item:ale`; локаль закрыла `machine.assembler`, `item.grain` и `recipe.make_turnip_seeds`. Лиса/паводок остаются украшением/долгом по D-005. |
| loop/balance | `4` | Хмель входит в «добудь» (сбор на опушке) и «построй» (assembler, 200 Вт, 20 мин); доминирующей стратегии нет, эль не вытесняет воду по гидратации. Неизменно помнить: 1 взрослое растение даёт 3 хмеля (stage 2 + byproducts 2) → 6 элей за цикл; `tag:alcohol` по-прежнему не даёт настроения/риска. |
| ux/clarity | `4` | Тексты en/ru согласованы между собой и с числами; закрыты дыры локализации у главных участников новой цепочки (`assembler`, `grain`) и у ранее добавленного рецепта семян репы. Мелочь: «months/месяцами» при ровно 30 сутках. |

## code

```text
[blocker] нет.

[major] data/items/ale.json:15 + locales/{en,ru}.json:268-271 — spoilage_s = 2592000
  (30 суток) при тексте «keeps for months» / «хранится месяцами» (множественное
  число). Игрок read-ит обещание «месяцев», а портится через месяц. Не блокер
  (число и текст больше не противоречат друг другу качественно и не сравниваются
  с водой), но привести в точное согласие: либо spoilage_s >= 60 суток, либо
  текст «keeps for a month / хранится месяц». Также tag:alcohol не читает ни
  один .cpp — эль остаётся просто едой/питьём с числами.

[major] data/creatures/fox.json + data/events/spring_flood.json — остались в
  data/** без переработки: fox почти пофайловый клон lynx по нише (ночной
  хищник, тот же body/атаки/abilities), spring_flood не имеет сезонного поля в
  схеме и пикера событий, т.е. игрок его не увидит. По D-005 это «отложить/
  переработать», но отдельной задачи/удаления в этом диффе нет. Закрыть
  отдельной задачей (см. actions), не блокер для M46-DATA-01.

[minor] tests/data/validate/test_data_validator.cpp:76,81-85 (коммит 6b79680) —
  правка корректна и снимает зону M46-DATA-01, но kMinShippedDefs = 332u
  остаётся магической константой (комментарий обещает «не хардкодим»), а
  kDefDirectories дублирует kDirectories из src/data/validate/validate_data.cpp:
  при добавлении нового каталога дефов в валидатор, но не в тест, проверка
  defs_checked >= def_files перестанет ловить потерю файлов в этом каталоге.
  Лучше экспортировать список каталогов/считать минимум из реестра.

[minor] data/machines/assembler.json:22-31 — в allowed_skills по-прежнему нет
  skill:farming, хотя recipe:make_turnip_seeds (и make_seed_packet) объявляют
  skill:farming и machine_tags ["tag:assembler"]. Класс тот же, что закрытый
  skill:brewing; сейчас не падает только потому, что allowed_skills ещё не
  enforce-ится. Закрыть отдельной мелкой правкой data/**.

зона: ok — собственный дифф f7862a9 в data/** и locales/**; 2 tasks/evidence
  лога — обязательные артефакты DoD, не код. tests/data/validate/... вынесен в
  отдельный коммит 6b79680 (M46-DATA-01 его не содержит). Замечание процессу:
  у M46-TESTDATA-01 нет task yaml/строки в батче.
тесты: ok — evidence M46-DATA-01 rc 0 (validate-data 339 defs; validate-schemas
  19 схем/339 примеров) + M46-TESTDATA-01 data_validate passed на 339 дефах.
  Не хватает прогона data_loc-теста в evidence этой задачи (паритет ключей
  проверен статически по диффу).
риски:
  - assembler начнёт enforce allowed_skills → make_turnip_seeds/make_seed_packet
    станут невыполнимы без skill:farming в списке (тот же класс, что был с
    skill:brewing);
  - следующий контентный коммит добавит каталог дефов, а тест и валидатор
    разойдутся в списках kDefDirectories/kDirectories;
  - fox/spring_flood останутся в игре как «контент», хотя D-005 просит
    переработку/отложку.
```

## design

```text
[major] Лиса и паводок (см. code) — игрок не получает нового решения: fox
  дублирует уже существующую рысь по ночному хищнику/добыче, а spring_flood
  инертен без пикера событий и сезонного поля. Альтернатива по D-005:
  отдельной задачей либо убрать оба дефа из data/ до появления потребителя,
  либо переработать fox в пустующую нишу (падальщик, вредитель склада,
  прибрежный зверь) и spring_flood — только после сезонного фильтра в схеме.

[major] Эль всё ещё «хлеб, который плещется»: tag:alcohol не читает ни один
  .cpp, мысли/бонус настроения к нему не подключены. Числа теперь честные,
  но причина выбрать эль вместо еды/воды чисто логистическая (стек 8, 420 мл).
  Альтернатива: либо отдельной задачей дать мысль/эффект «выпил» (канал
  thought.good_meal уже есть), либо явно записать в DECISIONS, что эль на этом
  этапе — только еда/вода без механики настроения.

[minor] Баланс пивной цепочки здоровый: assembler, 200 Вт, 20 мин, 1 хмель на
  2 эля, гидратация ниже water_bottle, калории 180/0.5 кг против хлеба 600/кг —
  эксплойта нет. Но 1 растение хмеля (stage 2 + byproducts 2) даёт 3 хмеля →
  6 элей за цикл ~10 дней; зафиксировать это в первом баланс-проходе.

нужность: средняя. Изменения дают первую реально достижимую цепочку на
  skill:brewing и закрывают дыры локализации у assembler/grain/make_turnip_seeds;
  fox/spring_flood по-прежнему ценности в игре не несут.

игровой цикл: усиливает «добудь» (дикий хмель) и «построй» (assembler + варка);
  «защити» не затрагивает; fox дублирует существующее «добудь», паводок вне петли.

баланс: доминирующей стратегии и бесконечного ресурса нет; эль не заменяет
  воду по гидратации, но даёт стек 8 и калории; следить за выходом хмеля 3:1.

фан: руками — найти хмель у изгородей/опушки, поставить варку, взять эль в
  дорогу. Награда пока чисто численная; мысль/эффект «выпил» сделали бы выбор
  осмысленнее, но это уже отдельная механика.

упростить: ядро ценности — 4 файла цепочки (hops, ale, brew_ale, assembler) +
  ключи локализации к ним; остальное — либо закрытие дыр (make_turnip_seeds),
  либо украшение.

выбросить/отложить: fox (клон lynx) и spring_flood (без сезонного поля и
  пикера) — до переработки/отдельной задачи, как и записано в D-005.
```

## verdict

`approve`

## actions

1. Отдельной задачей по D-005 убрать из `data/**` или переработать
   `data/creatures/fox.json` (занять пустующую нишу: падальщик / вредитель
   склада / прибрежный зверь) и `data/events/spring_flood.json` (до появления
   сезонного поля в схеме и пикера событий — удалить или пометить как шаблон
   вне shipped-набора).
2. В `tests/data/validate/test_data_validator.cpp` убрать дублирование списка
   `kDefDirectories` с `src/data/validate/validate_data.cpp::kDirectories`
   (единый источник или проверка полноты) и заменить `kMinShippedDefs = 332u`
   на вычисляемое/документированное значение; заодно зарегистрировать
   `M46-TESTDATA-01` в task yaml/доске (или перенести атрибуцию в существующую
   задачу), чтобы коммит имел traceability.
3. В `data/items/ale.json` + `locales/{en,ru}.json` согласовать «months/месяцами»
   с 30 сутками (поднять `spoilage_s` до ~60 суток или сменить текст на
   «a month/месяц») и добавить `skill:farming` в
   `data/machines/assembler.json` `allowed_skills` под
   `recipe:make_turnip_seeds`/`make_seed_packet`.

## evidence

- `tasks/evidence/M46-DATA-01.worktree.data.log` — `./scripts/validate-data.sh`,
  `rc: 0`, `data ok: 339 defs` (подтверждает синтаксис/уникальность id/
  ссылки и прохождение правила plant wild/farm для `plant:hops`).
- `tasks/evidence/M46-DATA-01.worktree.test.log` — `python3
  scripts/validate-schemas.py`, `rc: 0`, `validate-schemas: ok (19 схем, 339
  примеров)`.
- `tasks/evidence/M46-TESTDATA-01.worktree.build.log` — сборка
  `data_validate_tests`, `rc: 0`.
- `tasks/evidence/M46-TESTDATA-01.worktree.test.log` — `ctest --test-dir
  build/tasks/M46-TESTDATA-01 -R data_validate --output-on-failure`, `rc: 0`,
  `data_validate` passed 0.07 s на 339 дефах; вместе с этим 0 warnings/orphans
  и подтверждение, что тест уже без хардкода 338 (иначе старый ассерт упал бы
  на 339).
- Повторно тесты/скрипты не запускал: evidence зелёный и не противоречит
  диффу/текущему дереву (339 defs, test_data_validator.cpp с
  `count_shipped_def_files`). Выводы по ru/en паритету и зоне — статические
  по `git show f7862a9`, `git show 6b79680`, `git show 8480ed5` и чтению
  файлов.
