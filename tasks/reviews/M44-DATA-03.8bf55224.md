# Critic report — `M44-DATA-03`

- task: `M44-DATA-03`
- commit: `9450c15..8bf55224` (short `8bf5522`; parent 9450c15 — батч M44, baseline `e85e656`)
- zone: `["data/items/**", "data/plants/**", "data/recipes/**", "data/tools/**", "locales/**"]`
- date: `2026-12-14`
- critic: `critic`

> Оговорка метода: в этой сессии `shell`/`git` запрещены (`Permission denied: shell`),
> поэтому `git diff`/`git show --stat`/`scripts/zone-check.sh` и валидаторы я
> запустить не смог. Ревью опирается на (а) текущее дерево на HEAD `052f3e1`
> (между `8bf55224` и HEAD правки касались `src/`, `tests/`, `docs/`, `tasks/`,
> но не `data/items|plants|recipes|tools` и не `locales/` — по reflog и по
> содержимому), (б) task yaml, (в) статическую сверку ссылок и схем. Точную
> атрибуцию изменений и `zone-check` должен подтвердить интегратор по диффу.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | `plant:turnip` byproducts seeds >= 2, цикл не убыточен | выполнено | `data/plants/turnip.json`: посадка `seeds amount=2` (стр.13), byproducts `item:turnip_seeds count=3` (стр.17) → 3 ≥ 2, чистое +1 к семенам за цикл. `probability_pct` не задан → 100%. |
| 2 | `data/tools/sickle.json` + рецепт/ссылка; нет unresolved | выполнено (вручную) | `data/tools/sickle.json` есть (`tool:sickle`, skill `skill:farming`, eff 1.3); `data/items/sickle.json` с inline-tool статами; `recipe:make_sickle` выдаёт `item:sickle`; `recipe:cut_straw_fiber` требует `tool:sickle`. Ручная сверка: `fiber`, `skill:farming/smithing`, `item:steel_bar/plank`, `tool:hammer`, `machine:assembler` (recipe_tags `tag:assembler`) — все резолвятся. Зелёного лога нет, поэтому «нет unresolved» не доказано тулом. |
| 3 | straw используется в рецепте или удалён; 0 orphan/warnings | частично | Потребитель есть: `recipe:cut_straw_fiber` (`item:straw`×3 → `material:fiber`×2), источник — `plant:rye` byproduct `item:straw`×2. «0 orphan/warnings» объявленными `checks` **не проверяется**: `validate-data.sh` не считает orphans и не смотрит `plant:*`; единственный 332/0-orphan/0-warning ассерт — `tests/data/validate/test_data_validator.cpp:119-138` (вне checks и вне зоны задачи). Лога нет. |
| 4 | ru/en паритет | выполнено | `locales/ru.json` и `locales/en.json` — оба ровно 262 строки, идентичный порядок ключей; новые `item.sickle`, `item.turnip_seeds`, `item.straw`, `plant.turnip`, `plant.rye`, `recipe.make_sickle`, `recipe.cut_straw_fiber`, `tool.sickle` стоят на одних и тех же строках (226–243) в обоих файлах. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | Данные связны, ссылки резолвятся, цикл не убыточен, straw имеет producer+sink. Минус — фрагментация семян репы и расхождение `plant.wheat.desc`/byproducts. |
| tests | 2 | Объявленные `checks` не покрывают «0 orphan/warnings/332»; нужный ассерт живёт в чужой зоне и хардкодит `332`; evidence-логов нет вообще. |
| zone | 3 | По содержимому правки укладываются в `data/**`+`locales/**`, но `zone-check` я не мог запустить; хардкод `332` в `tests/data/validate/**` требует подтверждения, что его не правил этот кодер. |
| need | 4 | Реально закрывает убыточный семенной цикл и вешает на солому потребителя — не механика ради механики. |
| loop/balance | 3 | Цикл исправлен; но репа оторвана от общей семенной экономики, а straw→fiber (3→2) — слабый sink при бесплатном волокне из культур. |
| ux/clarity | 4 | ru/en паритет точный, ключи и тексты ясные, desc репы/соломы информативны. |

## code

```text
[blocker] tasks/evidence/ — нет ни одного лога M44-DATA-03 (в каталоге только
  README.md), а в task yaml нет поля evidence. AGENTS.md §6 и §10 требуют
  evidence (rc + хвост) для закрытия; без него acceptance #2/#3 не доказаны,
  задачу нельзя переводить в done. Снять логи и приложить к yaml.

[major] checks не покрывают acceptance. checks.test =
  "validate-data.sh && validate-schemas.py". Первый не считает orphans и
  игнорирует plant:* (plant нет в CHECK_PREFIXES), второй — схема-валидация.
  «0 orphan/warnings» и «332 defs» проверяет только
  tests/data/validate/test_data_validator.cpp:119-138 (validate_data(shipped_data),
  CHECK(report.defs_checked == 332u), CHECK(report.orphans.empty()),
  CHECK(report.warnings.empty())). Этот тест не входит в checks задачи и лежит в
  tests/data/validate/** — вне зоны content. Следствие: (1) DoD-критерий не
  покрыт объявленными проверками; (2) если счёт дефов вырос до 332 именно в этом
  коммите, то хардкод 332 в тесте пришлось править вне зоны → возможное
  нарушение зоны. Нужен diff/zone-check, чтобы это исключить.
  Проверить: scripts/zone-check.sh tasks/M44/data_turnip_fix.yaml 9450c15.

[minor] data/plants/wheat.json:18 vs locales/en.json:213 / ru.json:213 —
  desc обещает «harvest leaves straw behind / после уборки оставляет солому»,
  но byproducts пшеницы дают material:fiber, а item:straw даёт только рожь.
  Либо добавить item:straw в byproducts wheat, либо поправить desc — сейчас
  текст и данные расходятся.

[minor] data/recipes/cut_straw_fiber.json — 3 straw → 2 fiber на assembler,
  60 c. Волокно уже падает бесплатно из wheat/vegetables/turnip (по 1) и
  производится из зерна. Рецепт — почти мёртвый sink (конвертирует более
  дешёвый straw в чуть менее дешёвый fiber с потерей 3→2). Либо усилить выгоду
  (3 straw → 3-4 fiber, или выход в другой материал: подстилка/утепление), либо
  признать sink намеренным.

зона: не подтверждено (shell недоступен). По содержимому — только data/** и
  locales/**; hazards: хардкод 332 в tests/data/validate/**.
тесты: объявленные checks не трогают reachability/orphans; нужный ассерт —
  tests/data/validate/test_data_validator.cpp:119-138 (вне зоны/checks).
риски: хардкод `332` в тесте: любая будущая правка числа дефов (любой content-
  задачей) роняет чужой тест — нужен либо счётчик без магического числа, либо
  явный контракт «data_validate_test обновляет tester по caused_by».
```

## design

```text
[major] Репа оторвана от общей семенной экономики. wheat/rye/vegetables
  используют общий item:seeds (производится recipe:make_seed_packet:
  wheat×2+veg×1+fiber×1 → seeds×4). Репа же требует отдельный
  item:turnip_seeds, который производится только самой репой (byproduct) и не
  имеет ни рецепта-моста, ни (по data) worldgen-узла/стартового набора.
  Сценарий: игрок наладил make_seed_packet, сеет пшеницу/рожь/овощи, но репу
  посадить не может — generic seeds к репе не применимы, а turnip_seeds взять
  неоткуда. `tag:raw` на turnip_seeds прячет это от reachability-валидатора
  (тот считает любой tag:raw доступным с начала — так же, как item:turnip/
  wheat/straw), но реального источника в данных нет. Альтернатива: либо
  перевести репу на общий item:seeds (и убрать отдельный сид), либо добавить
  recipe:make_turnip_seeds (item:turnip + item:seeds → turnip_seeds) и/или
  worldgen-узел, и зафиксировать решение в docs/design/DECISIONS.md.

[minor] cut_straw_fiber как единственный смысл соломы — «галочка», а не
  решение игрока: солома бесплатна (byproduct ржи), волокно тоже почти
  бесплатно. Если солома нужна ради подстилки/утепления/растопки (см.
  item.straw.desc), лучше дать ей потребителя в этих системах (bed/утепление/
  растопка), а не ещё один рецепт волокна.

нужность: средняя-высокая — исправление убыточного цикла и закрытие orphan
  соломы объективно нужны; сам серп — логичное дополнение к уборке.
игровой цикл: усиливает шаг «добудь/построй» (неубыточные семена = устойчивая
  ферма; серп = инструмент уборки). Дублирование: cut_straw_fiber дублирует
  получение волокна из культур.
баланс: «одной кнопки» нет; цикл репы +1 семя/цикл — мягко, без бесконечного
  ресурса. Риск: репа недостижима на холодном старте (см. major).
фан: решения в минуту почти не добавляет (это фикс экономики, не активность
  игрока) — и это нормально для data-задачи.
упростить: свести репу к общему item:seeds — минус один сид-деф, минус
  фрагментация, цикл сохраняется.
выбросить: отдельный item:turnip_seeds (если не нужен сюжетно «особый
  посадочный материал репы»); либо оставить, но дать мост из item:seeds.
```

## verdict

`needs work`

## actions

1. Снять evidence для задачи и приложить к yaml: `tasks/evidence/M44-DATA-03.8bf55224.test.log` (хвост `validate-data.sh` → ожидается `data ok: 332 defs`, и `ctest --test-dir build -R data_validate` → 332 дефа, 0 warnings, 0 orphans) и `...8bf55224.data.log` (`validate-schemas.py`, rc 0); добавить поле `evidence:` и `state: review`.
2. Прогнать `scripts/zone-check.sh tasks/M44/data_turnip_fix.yaml 9450c15` и подтвердить по диффу, что `tests/data/validate/test_data_validator.cpp` (хардкод `332`) не правился этим кодером; если правился — откатить и вынести правку 332 в задачу `tester` с `caused_by: [M44-DATA-03]`, а тест сделать без магического числа.
3. Решить судьбу `item:turnip_seeds`: либо перевести репу на общий `item:seeds` (как wheat/rye/vegetables), либо добавить реальный мост `recipe:make_turnip_seeds` (`item:turnip` + `item:seeds`) и/или worldgen-узел; решение записать в `docs/design/DECISIONS.md`, заодно выровнять `plant.wheat` (desc обещает солому, byproducts дают fiber).

## evidence

- `tasks/evidence/` — просмотрено: присутствует только `README.md`, логов `M44-DATA-03.*` нет (блокер DoD, перезапуск не выполнял — shell недоступен).
- `data/plants/turnip.json:13,17` — посадка 2 / byproduct-семена 3 → цикл не убыточен.
- `data/recipes/cut_straw_fiber.json:6-16` — потребитель соломы и требование `tool:sickle`.
- `data/tools/sickle.json`, `data/items/sickle.json`, `data/recipes/make_sickle.json` — связка tool/item/recipe.
- `data/plants/rye.json:18` — источник соломы; `data/plants/wheat.json:15-19` — расхождение с desc.
- `src/data/validate/data_validator.cpp:454-477,632-680` — reachability: `tag:raw` = доступно с начала; замыкание только по рецептам, plant-byproducts не учитываются.
- `tests/data/validate/test_data_validator.cpp:119-142` — единственный ассерт 332/0 orphan/0 warning (вне checks и вне зоны задачи).
- `locales/en.json` / `locales/ru.json` — 262 стр., паритет ключей подтверждён построчно.
