# Critic report — `M47-UI-PANELS-01`

- task: `M47-UI-PANELS-01`
- commit: `a2cadd7` (`a2cadd7~1..a2cadd7`)
- zone: `["godot/ui/panels.gd", "godot/ui/selftest_panels.gd"]`
- date: `2026-12-16`
- critic: `critic`

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | §7.18: панель O показывает 10 основных целей с [x]/[ ]/→ и прогрессом p/t, 4 дальние вехи, счётчик «основные N/10», подвал со сложностью и языком; пустой или короткий status даёт «— (нет данных)» или обрезку по минимальной длине без падения | выполнено | `godot/ui/panels.gd:1360-1469`: `_text_milestones` читает `goal_keys/done/progress/target` по минимальной длине, счётчик `ui.milestones.counter` (4/10), `_goal_row` даёт `[x]/[ ]/→`, `p/t` с клампом, после 10/10 — `ui.milestones.distant` + 4 дальние вехи + `ui.milestones.all_core`; подвал `_milestones_footer_lines` (`сложность: Обычный · язык: RU`). Пустой статус → `— (нет данных)` (`:1467`), короткие массивы → 2 строки без падения (`:1404`). Покрыто selftest: `selftest_panels.gd:670-730` (4/4, 10/10, дальние, подвал, empty, short) |
| 2 | §7.19: панель H: секция [ПЕРВЫЕ ШАГИ] с чек-листом 7 шагов, строка F9 язык, все 18 пар панелей, последняя строка достижима PgDn/End; headless selftest_panels открывает все 18 панелей, body не пуст, последняя строка видна, 0 SCRIPT ERROR | выполнено | `panels.gd:1878-1948`: секции в порядке `[ПЕРВЫЕ ШАГИ]` → камера → приказы → время (`help.language` = «F9 — язык RU/EN») → `[ПАНЕЛИ]` 9 строк × 2 = 18 пар → footer (колесо/Tab/PgUp); пустой `tutorial_keys` → `—` (`help.steps_empty`). selftest `:732-776` (7 шагов, F9, 9 строк пар, 18 хоткеев, пустой чек-лист); общий прогон 18 панелей `:283-400`; evidence `SELFTEST OK: 409 checks passed`, `rc: 0`, `check-godot: ok` |
| 3 | §7.21: при locale=en отрисованные строки всех 18 панелей и справки/целей не содержат кириллицы, кроме динамических полей симуляции; перевод через `_t()` с прочерком при отсутствии ключа | частично | 15 переводимых панелей + заголовки всех 18 действительно без кириллицы: `_t()/_fmt()` (`panels.gd:1037-1068`), `_panel_header`/`active_title` через `panel.<panel>`; selftest `:778-798` проверяет en по sample-статусу (ASCII-динамика), отсутствующий ключ → `DASH` (`:797`). Но тела T/I/L остаются hardcoded ru (`panels.gd:1317-1339/1539-1548/1574-1581`) и осознанно исключены в selftest `HARDCODED_RU_PANELS` (`selftest_panels.gd:56`, `:790`), что опирается на D-009/D-014. Литеральное «всех 18 панелей» в acceptance/§7.21 с D-014 не синхронизировано — см. `[major]` в code/design |
| 4 | §7.22 (часть panels): F9 переключает ru↔en за один кадр: открытая панель, цели и справка перерисовываются без перезапуска; PANEL_ORDER и 18 панелей не расширялись, обратная совместимость milestone_* сохранена | выполнено | Кэш `_text_key` включает `lang=` (`panels.gd:729-731`), мини-карта — `language` в ключе (`:1717`, `:1725`) и `_minimap_language` в `invalidate_caches` (`:248`); selftest `:800-838` переключает ru→en на открытых O/H и сверяет текст без `await` (перерисовка в том же вызове `update_status`), обратно ru. `PANEL_ORDER`/`PANEL_TITLES` — 18 (`selftest :271-274`), legacy-статус с 60 `milestone_text` по-прежнему рисуется (`panels.gd:1446-1466`, selftest `:397-400`) |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | O/H по спеке, локализация 15 панелей + 18 заголовков, `_t` с прочерком/фолбэком, язык в ключах кэша U/O/мини-карты. Минусы: `done_core` из `sc_milestones_done` без клампа (`:1415-1416`), `core_count` без привязки к `limit`, несинхронизированный статус T/I/L vs §7.21 |
| tests | 4 | 409 проверок: O (4/4, 10/10+дальние, empty, short), H (7 шагов, F9, 18 пар, пустой чек-лист), en-0-кириллица 15+18, missing key → DASH, F9 ru↔en, регрессии U/Tab/resize/minimap/legacy 60 целей. Не хватает веток en-проверки (условные строки P/J, пустые массивы, ответ Q с tone) и key-parity теста `_t`-ключей против locales |
| zone | 5 | `git diff --numstat`: только `godot/ui/panels.gd` (518/213), `godot/ui/selftest_panels.gd` (319/9) и 3 новых лога `tasks/evidence/M47-UI-PANELS-01.worktree.*.log`; контракты/схемы не тронуты |
| need | 5 | Без O/H и перевода панелей M47 не закрывает ru/en и первые цели/шаги; от этой задачи зависят HUD-связка и M47-UI-WORKSTATUS/FOLLOWUP |
| loop/balance | 4 | O превращает 10+4 целей в читаемую лестницу с прогрессом и «→», H — постоянная памятка 7 шагов и F9; баланс не меняется, одной кнопки/тупика нет. Минус — на en торговля (T) остаётся русской по D-014 |
| ux/clarity | 4 | Понятные счётчик/подвал/маркеры `[x]/[ ]/→`, секции H и 18 пар; мелочи: «помощь» в `ui.menu.help` против «СПРАВКА [H]», пропущенный ключ выглядит как «—» (не отличает норму от дыры в локали), T/I/L на en — ru |

## code

```text
[major] tasks/M47/ui_panels.yaml:19 vs godot/ui/selftest_panels.gd:56,790 — acceptance #3 говорит «строки всех 18 панелей … без кириллицы при en», а тела T/I/L hardcoded ru (D-009/D-014) и selftest молча пропускает их через HARDCODED_RU_PANELS. Сценарий: игрок на en открывает T/L/I и видит русские «караваны/поставки/дела/приговоры/бонус/праздники»; формально критерий не выполнен, а будущий reviewer/acceptance-скрипт будет спорить с кодом. Это не дефект реализации (решение D-009/D-014 принято), но требуется явная запись D-0NN, синхронизирующая §7.21/acceptance с D-014 (исключить тела T/I/L, заголовки 18 переводить), либо отдельная content-задача с ключами ui.trade/justice/culture.* до закрытия батча
[minor] godot/ui/panels.gd:1415-1416 — если status содержит goal_* (14) и legacy sc_milestones_done > core_count (смешанный/устаревший статус, например 60-целевой sample с новыми массивами), счётчик рисует «основные 30/10», а core_complete может сработать не по факту 10/10. Клампить sc_milestones_done к [0, core_count] или считать done_core по goal_done[0..core_rows); сценарий покрыть фикстурой
[minor] godot/ui/panels.gd:1405-1410 — core_count берётся из статуса без привязки к limit: при goal_core_count=14 и коротких массивах (2 строки) счётчик «основные N/14», а range(core_count, distant_end) после 10/10 даст пустой/смещённый блок; ограничить core_count = clampi(..., 1, limit) (или 10 по спеке) 
[minor] godot/ui/selftest_panels.gd:778-798 — en-прогон рендерит только sample-статус: условные ветки ui.animals.covered/feed/pasture (sc_herd_covered/sc_herd_feed/sc_grazed), ui.residents.empty (пустой residents), ui.milestones.empty, ответ Q с tone не попадают в проверку — кириллица/сырой фолбэк в этих ветках пройдёт мимо «0 кириллицы»; добавить фикстуры веток
[minor] tasks/evidence/M47-UI-PANELS-01.worktree.bench.log — это не бенч, а копия `bash scripts/check-godot.sh` (и check-godot уже в godot.log); checks.bench в задаче нет, перф-факт — строка `SELFTEST perf` в godot.log (cached=240.6 us/frame, full=1547.0 us/frame, speedup=6.4x). build.log снят `cmake --build build/debug --target neon_depths` вместо configure/build в `build/tasks/M47-UI-PANELS-01` из checks.build; rc 0 у всех, для DoD достаточно, но лог bench-имени вводит в заблуждение
зона: ok (`godot/ui/panels.gd`, `godot/ui/selftest_panels.gd`; плюс новые логи в `tasks/evidence/**`)
тесты: ok (evidence: build rc 0, `SELFTEST OK: 409 checks passed`, `check-godot: ok`; повторно не запускал — логи зелёные и соответствуют HEAD); не хватает веток en-проверки и key-parity теста
риски: (1) `_t()` при отсутствии ключа даёт «—», поэтому пропущенный ключ (в том числе новые строки J/P/K из M47-CONTENT-01 review) не валит тест «0 кириллицы» и утекает игроку прочерками; (2) T/I/L vs §7.21 без D-0NN будет снова всплывать на reviewer/critic; (3) ключ кэша O/U берёт язык из status["language"] или sim.get_language() — если будущий хост перестанет отдавать и поле, и метод, F9 не сбросит кэш открытой панели
```

## design

```text
[major] Противоречие D-009/D-014 и §7.21/acceptance: en-игрок в панели T (торговля — шаг обучения 6 и цель 6) видит русские подписи, а selftest молча пропускает 3 панели. Для петли это бьёт по шагу «торговля» на en; для процесса — оставляет расхождение задачи с принятым решением. Альтернатива: зафиксировать D-0NN «тела T/I/L остаются ru до M48, из §7.21 исключены; заголовки 18 переводятся», обновить acceptance M47-UI-PANELS-01 и комментарий HARDCODED_RU_PANELS; либо content-followup с ui.trade/justice/culture.* и убрать исключение в selftest
[minor] ru «помощь» (ui.menu.help) против «СПРАВКА [H]»/panel.help — в справке H панель H подписана «помощь», хотя открывается как «СПРАВКА»; выровнять на «справка» (уже отмечено в M47-CONTENT-01)
[minor] Панель O показывает только title и p/t, без goal.<key>.hint (ключи есть и используются ascii_view/HUD); для 10 основных целей хватает HUD/справки, добавлять подсказки в O в M47 не стоит — панель станет длинной; зафиксировать как M48-идею, если игроки будут спрашивать «как»
нужность: высокая
игровой цикл: усиливает ступени «копать → убежище → грядки → люди → слитки → торговля → рейд»: O даёт полную лестницу 10+4 целей с прогрессом и указателем →, H — постоянный чек-лист 7 шагов, F9 и все 18 пар; HUD-строка дублирует краткое состояние, но H/O — полный справочник (намеренно, §5.3–5.4)
баланс: не меняет; линейная лестница целей + свободный порядок выполнения (D-007), «одной кнопки» и тупика нет; 4 дальние вехи после 10/10 дают продолжение без новой валюты
фан: игрок впервые видит, что делать дальше, и может сверить прогресс по 14 целям без модалок и автопауз; минусы — даш при пропущенном ключе и русский текст T/I/L на en
упростить: нечего; selftest уже переиспользует старые проверки 18 панелей/1000 жителей/60 milestone и добавляет только новые ветки
выбросить: ничего; перевод T/I/L осознанно отложен — не тащить ключи в эту задачу, закрыть только записью решения/обновлением acceptance
```

## verdict

`approve`

Примечание: в `code`/`design` нет `blocker`; `[major]` про T/I/L vs §7.21 закрывается оркестратором/designer отдельной записью D-0NN (или content-followup) и синхронизацией acceptance, не переделкой кода панелей.

## actions

1. Оркестратору/designer: оформить D-0NN и синхронизировать `docs/design/m47-player-loop-goals.md` §7.21 и `tasks/M47/ui_panels.yaml` с D-009/D-014 — тела T/I/L остаются hardcoded ru и исключены из проверки 0 кириллицы (заголовки 18 переводятся), сослаться на D-0NN в комментарии `HARDCODED_RU_PANELS`; либо отдельной content-задачей добавить `ui.trade/ui.justice/ui.culture.*` в ru/en и убрать исключение.
2. В `godot/ui/panels.gd:1415` клампить `sc_milestones_done` к `[0, core_count]` (или считать `done_core` из `goal_done[0..core_rows)`) и в `selftest_panels.gd` добавить фикстуру смешанного статуса (`goal_*` 14 + `sc_milestones_done=30`) с ожиданием «основные 10/10» и 4 дальних вех.
3. Расширить en-блок `selftest_panels.gd:778-798`: прогнать ветки `animals` с `sc_herd_covered/sc_herd_feed/sc_grazed`, `residents` с пустым массивом, `milestones` с пустым/коротким статусом и `dialogue` с ответом/tone (ASCII), плюс добавить parity-проверку всех литеральных `_t("…")`/`_fmt("…")` и `goal.*`/`tutorial.*`/`panel.*`/`help.*` из `panels.gd` против `locales/ru.json` и `locales/en.json`.

## evidence

- `tasks/evidence/M47-UI-PANELS-01.worktree.build.log` — rc 0; `cmake --build build/debug --target neon_depths -j 2`, линковка `libneon_depths.template_debug.dylib` (не configure из checks.build — см. minor)
- `tasks/evidence/M47-UI-PANELS-01.worktree.godot.log` — rc 0; `godot --headless --path godot -s res://ui/selftest_panels.gd` → `SELFTEST metrics: ... page=36`, `SELFTEST perf: residents 1000 cached=240.6 us/frame, full_compose=1547.0 us/frame, speedup=6.4x`, `SELFTEST OK: 409 checks passed (18 panels, 1000 residents, 60 milestones)`
- `tasks/evidence/M47-UI-PANELS-01.worktree.bench.log` — rc 0; фактически `bash scripts/check-godot.sh` → `check-godot: ok` (не бенч, см. minor)
- `git diff --numstat a2cadd7~1..a2cadd7`: `godot/ui/panels.gd` 518/213, `godot/ui/selftest_panels.gd` 319/9, 3 новых evidence-лога; повторно selftest/сборку не запускал — evidence зелёный и снят по HEAD
- чтение HEAD: `godot/ui/panels.gd:1-2105`, `godot/ui/selftest_panels.gd:1-854`, `locales/en.json:1-733`, `locales/ru.json:434-585`, `src/main.cpp:6708-6768` (goal_*/tutorial_*/language/difficulty/sc_milestones_done), `docs/design/m47-player-loop-goals.md:185-370`, `docs/design/DECISIONS.md` D-006..D-009/D-014, `tasks/reviews/M47-CONTENT-01.a8c83dde.md`
