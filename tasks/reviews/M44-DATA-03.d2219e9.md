# Critic report — `M44-DATA-03`

- task: `M44-DATA-03`
- commit: `d2219e9` (short; parent `0127ac5`)
- zone: `["data/items/**", "data/plants/**", "data/recipes/**", "data/tools/**", "locales/**"]`
- date: `2026-12-16`
- critic: `critic`

> Оговорка метода: `shell` в этой сессии разрешён только для `git show*`/`git log*`,
> поэтому `scripts/zone-check.sh` и валидаторы я сам не запускал. Диff и
> evidence прочитаны напрямую (`git show d2219e9`, `read`), логи зелёные —
> по правилу критика не перезапускались.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | `plant:turnip` byproducts seeds >= 2, цикл не убыточен | выполнено | `data/plants/turnip.json`: посадка `item:turnip_seeds` amount=2 (стр.13), byproducts `item:turnip_seeds` count=3 (стр.17) → 3 ≥ 2, +1 семя/цикл. Difff этот файл не трогал — критерий закрыт прошлой итерацией (`8bf55224`) и не регрессировал. |
| 2 | `data/tools/sickle.json` + рецепт/ссылка; нет unresolved | выполнено | `validate-data.sh` rc 0 (`data ok: 339 defs`), `validate-schemas.py` rc 0 (19 схем, 339 примеров) — evidence `tasks/evidence/M44-DATA-03.worktree.{data,test}.log`. Связка `tool:knife`/`item:knife`/`recipe:make_knife` и `item:seeds`/`item:turnip` существуют, ссылки нового рецепта резолвятся. |
| 3 | straw используется в рецепте или удалён; 0 orphan/warnings | выполнено (с оговоркой) | Потребитель `recipe:cut_straw_fiber` (`item:straw`×3 → `material:fiber`×2) на месте; производители — `plant:rye` и теперь `plant:wheat` (`item:straw`×2). 0 unresolved доказан `data ok: 339 defs`; 0 orphan/warnings напрямую в логах задачи не снят, но следует из зелёного `data_validate` (`tasks/evidence/M46-TESTDATA-01.worktree.test.log`, ctest passed 0.07 s на том же worktree). |
| 4 | ru/en паритет | выполнено | Ключи `recipe.make_turnip_seeds` и `recipe.make_turnip_seeds.desc` добавлены симметрично в `locales/en.json` и `locales/ru.json` (стр. 230–231 в обоих, в коммите `f7862a9`), тексты соответствуют механике (2 выхода = «две горсти»). Сдвиги соседних ключей одинаковые. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 5 | Оба изменения согласованы с описаниями: `plant.wheat.desc` обещает солому — byproducts дают `item:straw`×2; мост `turnip + seeds → turnip_seeds×2` разрешает недостижимость семян репы. Валидаторы зелёные, 339 defs, 0 unresolved. |
| tests | 4 | Evidence есть и зелёный; хардкод `338` убран в отдельной задаче `M46-TESTDATA-01` (6b79680) — число дефов больше не ломает тест. Минус: собственный лог задачи не содержит `ctest -R data_validate`, поэтому 0 orphan/warnings висит на логе соседней задачи; `kMinShippedDefs = 332u` остался магическим числом вопреки комментарию. |
| zone | 4 | Дифф `d2219e9` — только `data/plants/wheat.json`, `data/recipes/make_turnip_seeds.json` (+ логи в `tasks/evidence/`, разрешены §2). Ключи локализации и правка теста пришли в чужих коммитах `f7862a9`/`6b79680` — атрибуция важна, но зону задачи содержимое не нарушает. |
| need | 5 | Закрывает реальную дыру: `item:turnip_seeds` не производился ничем, кроме самой репы, а generic `item:seeds` к репе не применялся; плюс убирает расхождение текста и byproducts пшеницы. |
| loop/balance | 4 | Мост дешёвый и логичный (1 репа + 1 семя → 2 семени репы, assembler + knife + farming 1), требует уже построенной линии. Репа даёт +1 семя/цикл, обмена «одной кнопкой» нет. Пшеница теряет 1 волокно, но получает 2 соломы (1.33 волокна через `cut_straw_fiber`), fiber-источников остаётся много — без тупика. |
| ux/clarity | 5 | ru/en паритет точный, desc рецепта объясняет и входы («доля зерновых семян»), и выход («две горсти»); desc пшеницы теперь не врёт. |

## code

```text
[major] tasks/M44/data_turnip_fix.yaml — в yaml всё ещё нет `evidence:`,
  `state:` и `critic:` (verdict pending/report), хотя логи уже лежат в
  tasks/evidence/. Это работа оркестратора, а не кодера, но без неё
  `validate-tasks.sh --strict` задачу не закроет. Дополнить поля и указать
  атрибуцию: ключи локализации — `f7862a9`, правка теста — `6b79680`.

[minor] tests/data/validate/test_data_validator.cpp:76 (коммит 6b79680,
  M46-TESTDATA-01) — `kMinShippedDefs = 332u` снова магическое число, а
  комментарий утверждает «точное число не хардкодим». При этом новая
  проверка `defs_checked >= count_shipped_def_files()` уже ловит молчаливую
  потерю файла; нижнюю границу лучше заменить на `defs_checked == def_files`
  либо на непустой минимум (>= 1), чтобы 332 не пришлось править снова.

[minor] docs/design/DECISIONS.md — решение по `item:turnip_seeds` (мост
  `recipe:make_turnip_seeds` вместо перевода репы на общий `item:seeds`)
  нигде не зафиксировано (grep по docs/ пуст). Прошлый critic просил
  записать выбор; это не ломает приёмку, но через полгода мотив «почему
  отдельный сид у репы» потеряется.

[minor] data/recipes/make_turnip_seeds.json — рецепт требует assembler и
  knife для «разбора репы на семена»; это согласуется с make_seed_packet,
  но если появится ручной/ранний вариант, его стоит добавить тем же мостом.

зона: ok — d2219e9 меняет только data/plants/wheat.json,
  data/recipes/make_turnip_seeds.json и tasks/evidence/* (evidence
  санкционирован AGENTS.md §2); locale-ключи и тест вынесены в
  f7862a9/6b79680. zone-check.sh не запускал (shell ограничен), сверка по
  git show.
тесты: ok (по evidence) — validate-data 339 defs rc 0, validate-schemas
  19/339 rc 0; 0 orphans/warnings подтверждается логом M46-TESTDATA-01.
  Своему логу M44-DATA-03 не хватает ctest -R data_validate.
риски: если в data/ появится def с двумя id в одном файле или новый
  каталог вне kDirectories, `defs_checked >= def_files` останется
  приблизительной; kMinShippedDefs придётся трогать при следующем
  изменении состава каталогов. Мост turnip+seeds→turnip_seeds даёт
  положительный размен (1 репа + 1 семя → 2 сида), но ограничен
  assembler/knife и +1 сидом на цикл — следить, чтобы им не начали
  «печатать» семена в обход фермы.
```

## design

```text
[minor] Мост `turnip×1 + seeds×1 → turnip_seeds×2` — приемлемый компромисс:
  он вводит репу в общую семенную экономику, не удаляя отдельный деф и не
  ломая существующий desc/item. Но игроку приходится делать лишний
  шаг-конвертер ради репы, тогда как wheat/rye/vegetables сеют на общий
  `item:seeds`. Альтернатива на будущее: либо оставить как есть и
  записать мотив в DECISIONS.md, либо позволить `item:seeds` сеять репу
  (если ассортимент решается на уровне UI грядки). Сейчас — не блокер.

[minor] Замена `material:fiber×1` на `item:straw×2` у пшеницы — чистый
  плюс для текста и соломы, но делает wheat чуть беднее на волокно;
  ближайший путь обратно — `cut_straw_fiber` (3 straw → 2 fiber) с
  серпом. Поскольку fiber дают ещё 8 растений и рецепты, тупика нет.

нужность: высокая — закрывает недостижимость семян репы (major прошлого
  ревью) и расхождение desc пшеницы с данными; минимальный дифф, без новой
  механики.
игровой цикл: усиливает шаг «построй/добудь» — семена репы теперь реально
  производятся в существующей фермерской цепочке (assembler + knife), а
  солома получает законного производителя к уже существующему потребителю.
  Дублирование: мост частично дублирует make_seed_packet как ещё один
  производитель посадочного материала.
баланс: «одной кнопки» нет; размен 1+1→2 и +1 семя/цикл мягкие, требуют
  skill:farming 1, tool:knife и assembler. Риск — лёгкая конвертация
  излишка репы в семена, но она упирается в assembler и время (300 c).
фан: решений в минуту не добавляет — это data-фикс, а не активность;
  зато убирает «висящий» рецепт и ложь в описании пшеницы.
упростить: ничего срезать не нужно; дифф d2219e9 уже минимален (2 файла).
выбросить: выкидывать нечего; отдельный `item:turnip_seeds` можно
  схлопнуть в общий `item:seeds` только отдельной задачей с миграцией
  локалей/дефов, сейчас не требуется.
```

## verdict

`approve`

(major про отсутствие полей в task yaml — оркестраторский шаг, закрывается
при обновлении yaml до `state: review`/`done`; блокеров в коде и дизайне нет.)

## actions

1. Оркестратору обновить `tasks/M44/data_turnip_fix.yaml`: добавить
   `evidence: [tasks/evidence/M44-DATA-03.worktree.data.log,
   tasks/evidence/M44-DATA-03.worktree.test.log]`, `state: review`/`done`,
   `critic: {required: true, verdict: approve, report:
   "tasks/reviews/M44-DATA-03.d2219e9.md"}` и в отчёте батча зафиксировать
   атрибуцию: locale-ключи `recipe.make_turnip_seeds*` — коммит `f7862a9`,
   правка `tests/data/validate` — `6b79680`.
2. Записать в `docs/design/DECISIONS.md` решение по `item:turnip_seeds`:
   оставляем отдельный деф и закрываем достижимость мостом
   `recipe:make_turnip_seeds` (1 turnip + 1 seeds → 2 turnip_seeds,
   assembler + knife, 300 c), причина — сохранить desc/теги репы; отметить
   альтернативу «перевести репу на общий `item:seeds`» как отложенную.
3. Tester-задачей (или в рамках следующей правки `tests/data/validate`):
   заменить `kMinShippedDefs = 332u` на `CHECK(report.defs_checked ==
   count_shipped_def_files())` без магического порога и приложить к
   evidence M44-DATA-03 лог `ctest --test-dir build -R data_validate`
   (0 orphans/warnings), чтобы acceptance #3 не опирался на чужой лог.

## evidence

- `tasks/evidence/M44-DATA-03.worktree.data.log` — `./scripts/validate-data.sh`,
  rc 0, `data ok: 339 defs` (прочитан, не перезапускался).
- `tasks/evidence/M44-DATA-03.worktree.test.log` — `python3
  scripts/validate-schemas.py`, rc 0, `validate-schemas: ok (19 схем,
  339 примеров)` (прочитан, не перезапускался).
- `git show d2219e9` — дифф: `data/plants/wheat.json` (fiber×1 →
  straw×2), новый `data/recipes/make_turnip_seeds.json`, два evidence-лога.
- `git show f7862a9` — локальные ключи `recipe.make_turnip_seeds` и
  `.desc` в en/ru (стр. 230–231), паритет сохранён.
- `git show 6b79680` — `tests/data/validate/test_data_validator.cpp`:
  `338` → `kMinShippedDefs=332u` + `defs_checked >= def_files`, лог
  `M46-TESTDATA-01.worktree.test.log` (ctest data_validate passed 0.07 s).
- `data/plants/{wheat,turnip,rye}.json`, `data/recipes/{make_turnip_seeds,
  make_seed_packet,cut_straw_fiber}.json`, `data/items/{turnip_seeds,
  straw,seeds,turnip,knife}.json`, `data/tools/knife.json` — статическая
  сверка ссылок и byproducts.
- `locales/{en,ru}.json:206-245,213` — паритет ключей и соответствие
  `plant.wheat.desc` новой соломе.
- `docs/**` — grep по `make_turnip_seeds|turnip_seeds` пуст: решения в
  `DECISIONS.md` нет (minor).
