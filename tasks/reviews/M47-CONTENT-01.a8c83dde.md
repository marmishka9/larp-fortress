# Critic report — `M47-CONTENT-01`

- task: `M47-CONTENT-01`
- commit: `HEAD (a8c83dde343f8d62938978b19e10def91b6be1a6)` — `M47-CONTENT-01`
- zone: `["locales/ru.json", "locales/en.json"]`
- date: `2026-12-16`
- critic: `critic`

> Примечание о проверке: инструмент `shell` в этом запуске вернул permission denied,
> поэтому `git diff --stat` и повторный `ctest` не перезапускались. Файлы
> `locales/ru.json`, `locales/en.json`, `src/data/loc/**`, `godot/ui/**` и логи
> `tasks/evidence/M47-CONTENT-01.worktree.*.log` прочитаны напрямую; счётчики и
> состав ключей проверены по строкам файлов. Логи сборки/тестов взяты из evidence.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | §7.20: идентичный набор и порядок ключей ru/en; все ключи `goal.*`, `tutorial.*`, `start.*`, `hud.*`, `help.*`, `panel.*`, `ui.*`, `common.*` из `godot/ui/**` и `goal_keys`/`tutorial_keys` есть в обоих файлах; `ctest -R data_loc` зелёный | выполнено | В обоих файлах 731 ключ (строки 2–732), наборы и порядок совпадают построчно; старый блок (строки 2–363, 362 ключа) сохранён, новый блок (364–732, 369 ключей) дописан одинаково. 14 id целей и 7 шагов обучения из §5.6 присутствуют (`goal.<id>.title/hint`, `tutorial.<step>.title/hint`). `ctest data_loc|data_validate` 2/2 passed, rc 0 (evidence test log). В `src/main.cpp` на этом HEAD ещё нет `goal_keys/tutorial_keys` (M47-LOOP-01 в другой зоне) — сверить ключи на его ревью |
| 2 | §7.23: ru/en формы множественного числа дают «1 житель / 2 жителя / 5 жителей» через `trn`; отсутствующий ключ/битый JSON не ломает загрузку (откат en → ключ) | выполнено | `common.resident.one/few/many/other` и `common.farm.one/few/many/other` есть в обоих файлах; ru `one/few/many` = житель/жителя/жителей и грядка/грядки/грядок; en `one/other` корректны (`few/many` — как дубликаты other). `trn`-категории и fallback уже покрыты `tests/data/loc/test_locale_table.cpp` (fixtures). Отдельного теста `trn` на repo-ключах `common.resident.*`/`common.farm.*` нет — см. `code`/`tests` |
| 3 | §5.6: неймспейсы `start.*`, `hud.*`, `tutorial.*` (7 шагов), `goal.*` (14), `help.*`, `panel.*` (18), `ui.<panel>.<field>`, `common.*`; старые ключи не удалены/не переименованы, новые дописаны в оба файла в одинаковом порядке | выполнено | Все перечисленные неймспейсы присутствуют: `start.*` 17 (включая `tutorial_on/off/loading/controls`), `hud.*` 6, `tutorial.*` 14, `goal.*` 28, `help.*` 28, `panel.*` 18, `ui.*` 237, `common.*` 21; итого 369 новых. Старые ключи (материалы/предметы/рецепты/существа/события/условия/сохранение) на месте. Замечание к формулировке: в задаче/спеке указано «262 старых ключа», фактически старых было 362 (731 − 369) — все 362 сохранены, но число в goal/acceptance/D-009 устарело. Полнота `ui.<panel>.<field>` для *новых* строк M47 (J/P/K) — см. design major |
| 4 | §7.20/D-009: ключи для строк панелей T/I/L торговли и динамических строк симуляции не добавляются (панели T/I/L остаются hardcoded ru; перевод динамики — вне рамок M47) | выполнено | В новых ключах нет `ui.trade.*`, `ui.justice.*`, `ui.culture.*`, нет ключей динамики (`event_log`, `io`, `tile_desc`, имён/описаний предметов сверх старых). Есть только `panel.trade/justice/culture` — это 18 заголовков панелей, требуемых §5.6. Обратная сторона: это прямо конфликтует с §7.21/acceptance M47-UI-PANELS-01 «0 кириллицы во всех 18 панелях при en» — см. design major |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | Набор/порядок ru/en, 369 новых ключей, сохранение 362 старых, отсутствие T/I/L и динамики, en без кириллицы — подтверждены. Минусы: ru `ui.topbar.report` оставлен английским `Report: {count}`; расхождение «262 vs 362» в описании; нет ключей для новых строк M47 J/P/K (см. design major) |
| tests | 3 | `data_loc`/`data_validate` зелёные (rc 0), но `data_loc` проверяет fixtures/shipped + паритет набора repo, а не 369 новых ключей, не порядок файла, не `trn` на `common.resident/farm`, не «en без кириллицы», не отсутствие T/I/L. `python3 json.load` из `checks.test` в evidence-логе не выполнялся; simdjson-загрузка в `data_loc` JSON валидирует |
| zone | 5 | Кодовая зона — только `locales/ru.json`, `locales/en.json`; task yaml и evidence вне кода (shell недоступен — `git diff --stat` не перепроверен, состав изменений взят из контекста запуска) |
| need | 5 | Без этих 369 ключей невозможны стартовый экран ru/en, 7 шагов обучения, 14 целей, справка, HUD и перевод панелей/правого меню — это вход всей волны M47-UI-* |
| loop/balance | 4 | Текстовый слой напрямую обслуживает петлю «копать → убежище → грядки → люди → слитки → торговля → рейд»: подсказки шагов и целей говорят, что делать игроку; баланс не затрагивается, формы счётчиков 1/2/5 корректны. Минус — разрыв с новыми строками J/P/K |
| ux/clarity | 3 | Основные ru/en строки короткие и совпадают со спекой (`ОБУЧЕНИЕ i/7`, `ЦЕЛЬ`, `ДАЛЬШЕ`, `ВСЕ ЦЕЛИ ВЫПОЛНЕНЫ`, `— (нет данных)`). Портят: `Report: {count}` в ru, «помощь» в меню против «СПРАВКА [H]» в панели, `goal.work.hint` «3/4 — build» (4 — это снести), риск показа сырого ключа при пропущенном ключе в UI |

## code

```text
[major] locales/ru.json:702 — "ui.topbar.report": "Report: {count}" оставлено по-английски в ru-локали (сейчас ascii_view.gd:1114 рисует "Report: %d"); после перехода TopBar на ключ русский игрок увидит "Report: N" — заменить на "Отчёт: {count}" (и проверить, что ключ есть в en как "Report: {count}"); тот же ключ в en не трогать
[major] locales/ru.json / locales/en.json (после 732) — нет ключей для новых строк панелей M47 из уже принятых спек: J (balance: свеж./хран., приход/расход/порча/потери, резерв, миграция: gate: food|reserve|water|warmup), P (скот/собаки, корм/сут, стада нет), K (blocked/unreachable/idle из M47-UI-WORKSTATUS). Сценарий: M47-UI-PANELS-01 / M47-UI-WORKSTATUS (зона godot/ui, locales им недоступна) переводят панели через _t(); без ключей либо остаётся кириллица в en → падает §7.21, либо UI печатает сырой ключ "ui.household.reserve" (латиница проходит проверку «0 кириллицы», но игрок видит ключ). Закрыть отдельной content-задачей до старта UI-панелей
[minor] locales/ru.json:646/474 / en.json — "ui.menu.help": "помощь" при "panel.help": "СПРАВКА [H]" и разделах help.*; в ru один и тот же экран называется «помощь» в меню и «справка» в панели/справке — выровнять на «справка»
[minor] locales/ru.json:402 / en.json:402 — "goal.work.hint": "3/4 — build" / «3/4 — строить»: 4 — это снос (help.command.build_remove «3 / 4 — wall / remove», tutorial.shelter.hint «3 — wall, 5 — door, 6 — floor»); заменить на «3 — стена (2 камня), 4 — снести» / "3 — wall (2 stone), 4 — remove", чтобы подсказка не учила неверному
[minor] locales/ru.json:725-732 — ru-ключи .other ("{count} жителя", "{count} грядки") не выбираются правилами ru (есть one/few/many), но для читаемости стоит продублировать many («жителей»/«грядок»); поведение не ломают
[minor] tasks/evidence/M47-CONTENT-01.worktree.build.log:3 и test.log:3 — evidence снят командой из build/tasks/M47-DATA-FOLLOWUP, а не configure-task M47-CONTENT-01, как в checks; test.log не содержит `python3 -c 'json.load(...)'` из checks.test. Это не блокер (data_loc сам парсит locales/ simdjson и rc 0, файлы валидны), но при закрытии стоит прогнать ровно checks-команду или зафиксировать причину в evidence батча
[minor] tests/data/loc/test_locale_table.cpp не проверяет repo-специфику новых ключей (порядок/набор 731, trn на common.resident/farm, отсутствие кириллицы в en, отсутствие ui.trade/justice/culture); ad-hoc python-проверка кодера в evidence-лог не попала. Зона content тесты не включает — вынести в отдельную задачу tester/validator
зона: ok (`locales/ru.json`, `locales/en.json`)
тесты: ok (data_loc + data_validate 2/2, rc 0), но покрытие repo-locale-правил тонкое
риски: (1) новый ключ, не попавший в файлы, в UI отрисуется сырым латинским ключом и пройдёт тест «0 кириллицы»; (2) UI-задачи волны 2 не смогут добавить ключи сами (зона godot/ui) — любая пропущенная строка J/P/K станет блокером их acceptance; (3) расхождение «262 vs 362» в task/спеке/DECISIONS может сбить следующий content-аудит
```

## design

```text
[major] Противоречие D-009/D-014 vs §7.21: D-009/D-014 и acceptance #4 этой задачи говорят «T/I/L остаются hardcoded ru, ключи не добавляем», а §7.21 и acceptance M47-UI-PANELS-01 требуют 0 кириллицы во ВСЕХ 18 панелях при locale=en. Сценарий: M47-UI-PANELS-01 переводит 15 панелей, открывает T/I/L на en — в теле кириллица, selftest_panels §7.21 падает (или его придётся ослабить в обход acceptance); UI-задача сама ключи добавить не может — locales вне её зоны, и волна встаёт. Альтернатива: до старта M47-UI-PANELS-01 либо (а) отдельной content-задачей добавить `ui.trade.*`, `ui.justice.*`, `ui.culture.*` в оба файла и перевести T/I/L в UI-PANELS, либо (б) новой записью D-0NN явно исключить T/I/L из §7.21 и из acceptance M47-UI-PANELS-01 (панели остаются ru-заглушкой, как и записано в D-014) — молчаливое расхождение оставлять нельзя
[major] Локаль отстаёт от принятых M47-спек по будущим строкам панелей: J (баланс/свеж./хран./приход/расход/порча/потери/резерв/причина gate), P (скот/собаки/корм в сутки/«стада нет»), K (blocked/unreachable/idle). Сценарий: UI-панели переведены на _t() с этими строками, а ключей нет → русские подписи в en или сырой ключ у игрока; как только «сырой ключ» проходит selftest «0 кириллицы», ошибка утекает в релиз. Альтернатива: эта же content-задача закрывает полный перечень ключей из `m47-balance-food-water` §5, `m47-player-loop-goals` §5.6 и M47-UI-WORKSTATUS (одним списком в обоих файлах) — это дешевле, чем второй проход по локали после старта UI
[minor] ru-полировка: "Report:" в TopBar, «помощь» vs «справка», «3/4 — build» в goal.work.hint; смысловые, но заметные игроку шероховатости
нужность: высокая
игровой цикл: усиливает шаг обучения/целей — 7 подсказок и 14 целей объясняют первые действия (копать, убежище, грядки, люди, слитки, торговля, рейд) и дают причину действовать; механик не дублирует и не добавляет, только текст
баланс: не затрагивает; формы счётчиков 1/2/5 корректны, «одной кнопки» не появляется
фан: игрок читает понятные названия клавиш/целей/шагов и может играть на ru/en; главный риск — сырой ключ или русский текст в en из-за пропущенных ключей в UI-задачах
упростить: срезать нечего; можно не дублировать start.difficulty.*/common.difficulty.*, но оба требуются §5.6, оставить
выбросить: ничего; перевод T/I/L осознанно отложен — тогда нужно явно поправить §7.21/acceptance UI-PANELS, а не оставлять противоречие
```

## verdict

`approve`

Примечание к вердикту: в `code` и `design` нет `blocker`, acceptance по диффу выполнен. `[major]`-замечания (ru `ui.topbar.report`, ключи новых строк J/P/K, противоречие T/I/L vs §7.21) обязан закрыть оркестратор отдельной content-задачей/записью D-0NN **до** старта M47-UI-PANELS-01 и M47-UI-WORKSTATUS; иначе они станут блокерами UI-задач.

## actions

1. В `locales/ru.json:702` заменить `"Report: {count}"` на `"Отчёт: {count}"`; там же выровнять `ui.menu.help` → «справка» и `goal.work.hint` → «3 — стена (2 камня), 4 — снести» / en `"3 — wall (2 stone), 4 — remove"`; после правки — `python3 -c 'import json; ...'` + `ctest -R data_loc` и записать логи в evidence.
2. До старта M47-UI-PANELS-01 / M47-UI-WORKSTATUS отдельной content-задачей добавить в оба файла в одинаковом порядке ключи новых строк M47: `ui.household.{balance,fresh,stored,income,expense,spoil,loss,reserve,migration,gate}`, `ui.animals.{herd,dogs,feed_per_day,no_herd}`, `ui.jobs.{blocked,unreachable,idle}` (русские и английские значения из `m47-balance-food-water` §5 и M47-UI-WORKSTATUS).
3. Оркестратору/designer зафиксировать новой записью D-0NN, как закрывается противоречие §7.21 с D-009/D-014: либо добавить `ui.trade/ui.justice/ui.culture.*` в content follow-up и включить T/I/L в selftest_panels, либо явно исключить T/I/L из §7.21 и acceptance M47-UI-PANELS-01; и в той же задаче добавить в `tests/data/validate`/скрипт проверку, что все `_t()`-ключи, `goal_keys`/`tutorial_keys` есть в обоих файлах, `trn` на `common.resident/farm` даёт 1/2/5, в `en.json` нет кириллицы, а в `ru/en` нет `ui.trade/ui.justice/ui.culture` (или они полны — по решению).

## evidence

- `tasks/evidence/M47-CONTENT-01.worktree.build.log` — rc 0; команда `cmake --build build/tasks/M47-DATA-FOLLOWUP --target data_loc_tests data_validate_tests -j 2` (не `M47-CONTENT-01`, см. minor); собраны `data_loc`/`data_loc_tests`
- `tasks/evidence/M47-CONTENT-01.worktree.test.log` — rc 0; `ctest -R 'data_loc|data_validate'` → 2/2 passed (`data_loc` 0.55 s, `data_validate` 0.11 s); команда без `python3 json.load` из `checks.test`
- чтение HEAD: `locales/ru.json` и `locales/en.json` — 731 ключ каждый, строки 2–363 старый блок (362), 364–732 новый блок (369), построчный паритет ключей; `grep` кириллицы в `en.json` — 0 совпадений; `locales/ru.json:702` — `"Report: {count}"`; новые ключи проверены против `docs/design/m47-player-loop-goals.md` §5.6/§7.20–24, `DECISIONS.md` D-006..D-009/D-014, `godot/ui/panels.gd`, `ascii_view.gd`, `main.gd` и `tests/data/loc/test_locale_table.cpp`
