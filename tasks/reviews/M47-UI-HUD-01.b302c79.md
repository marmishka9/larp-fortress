# Critic report — `M47-UI-HUD-01`

- task: `M47-UI-HUD-01`
- commit: `526ae0c..b302c79` (diff: `godot/ui/ascii_view.gd`, `godot/ui/selftest_hud.gd`; в коммит также вошли логи `tasks/evidence/M47-UI-HUD-01.worktree.{build,godot}.log`)
- zone: `["godot/ui/ascii_view.gd", "godot/ui/selftest_hud.gd"]`
- date: `2026-12-16`
- critic: `critic`

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | §7.17: HUD-строка под картой: обучение `ОБУЧЕНИЕ i/7`, цель `ЦЕЛЬ i/10 … p/t`, `ДАЛЬШЕ`, `ВСЕ ЦЕЛИ ВЫПОЛНЕНЫ · O — цели`; баннер `ЦЕЛЬ ВЫПОЛНЕНА` 8 с, после load не проигрывается; на 80×25 не перекрывает карту/лог/статус и не даёт SCRIPT ERROR | выполнено | `ascii_view.gd:366-388` (`_build_hud`), `:1320-1431` (`_hud_line`/`_refresh_hud`/`_update_goal_notice`), `:629-630,668-677` (layout). `selftest_hud.gd:367-470` проверяет все состояния строки, `Space — продолжить` при паузе, баннер по росту `goal_notice_seq`, сброс/load без баннера, `GOAL_NOTICE_MS == 8000`; `:561-572` — layout 640×400 (`_check_layout`: HUD 22 px, на всю ширину карты, без перекрытий с Frame/BottomLog/StatusLine/RightMenu). Лог `M47-UI-HUD-01.worktree.godot.log`: rc 0, `SELFTEST OK: 72 checks passed`, строк ERROR нет. C++ на load вызывает `setup_milestones()` (`src/main.cpp:7349`), сбрасывая `goal_notice_seq_ = 0`, поэтому post-load баннер действительно не играет. |
| 2 | §7.21: при `locale=en` отрисованные строки `ascii_view.gd` (правое меню, TopBar, StatusLine, HUD, BottomLog chrome) без кириллицы, кроме динамических полей симуляции; перевод через `_t()` | выполнено | В `ascii_view.gd` не осталось кириллицы в отрисовываемых литералах (grep по строкам с кириллицей — только комментарии). Все ключи `ui.menu.*`, `ui.designation.*`, `ui.alert.*`, `ui.topbar.*`, `ui.log.*`, `hud.*`, `weather.*`, `goal.<id>.title`, `tutorial.<id>.title/hint` есть и в `locales/en.json`, и в `locales/ru.json` (строки 381-428, 620-711 обоих файлов; порядок совпадает). `selftest_hud.gd:502-517` проверяет 0 кириллицы в title/topbar/right_menu/hud/bottom_log/designation/StatusLine на реальных `locales/*.json`. |
| 3 | §7.22 (часть ascii): F9 переключает ru↔en за один кадр: правое меню, HUD и статус перерисовываются без перезапуска и без потери состояния мира; вызывается `_host.toggle_language()` с fallback на `_sim.set_language` | выполнено | `ascii_view.gd:740-746` (F9 в `_input`), `:1231-1267` (`_toggle_language`: `host.toggle_language()` → fallback `sim.set_language`; `_refresh_after_language_toggle` тянет свежий `get_status`, чистит `_tr_cache` и `_last_*`, вызывает `panels.invalidate_caches()`+`update_status`, перерисовывает title/topbar/menu/log/hud). В `godot/ui/main.gd:485-489` `toggle_language()` уже есть и через `set_language()` пишет prefs. `selftest_hud.gd:472-550` проверяет оба пути (host и fallback), en↔ru, отсутствие кириллицы после F9, сохранность `world_marker`/`tick`/`slice_z`, и что хоткеи 2/0 не сломаны. |
| 4 | §7.25: цели/обучение/локаль не добавляют к тику > 0.1 мс на 1000 жителей и не выводят упаковку UI за бюджет 1 мс; headless `selftest_hud.gd` rc 0, 0 SCRIPT ERROR | выполнено (частично по evidence) | Дифф — только GDScript, тик C++ не затронут; `_t()` кэширует `ui_text()` в `_tr_cache` (`:1205-1221`), кэш чистится только при смене языка. Evidence-лог: rc 0, `SELFTEST perf: ascii_view refresh=0.179 ms/frame (1000 residents, budget 1.0 ms)`, `SELFTEST OK: 72 checks passed`. Замечание к evidence: в `tasks/evidence/` нет лога `bash scripts/check-godot.sh` (первая часть `checks.test`), а build снят в `build/debug`, не в `build/tasks/M47-UI-HUD-01`; см. `code/minor`. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | `4` | HUD/локаль/F9 работают по спеке, fallback'и и пустые/битые статусы обработаны (`_stat_bool/_stat_array` устойчивы к отсутствующим/строковым полям), load-баннер не проигрывается. Минус: нет обрезки длинной подсказки с «…» (кноб `tutorial_hint_clip_chars` из §4.1 не реализован). |
| tests | `4` | 72 проверки покрывают все 4 acceptance-пункта, включая fallback F9, layout 80×25 и perf; не покрыты: en-вариант HUD на шаге обучения, алерты/`event_pending` в en, цвет баннера и его истечение по реальному времени, открытая панель при F9 (частично зона panels). |
| zone | `5` | Изменены только `godot/ui/ascii_view.gd` и `godot/ui/selftest_hud.gd`; в коммите ещё два обязательных лога в `tasks/evidence/` (зона исполняющего проверку, не код). `include/contracts/**`, `godot/ui/main.gd`, `panels.gd`, `start_screen.gd` не тронуты. |
| need | `5` | Закрывает главный разрыв §1 спеки: до этого игрок не видел ни шага обучения, ни текущей цели, а первая цель была авто-выполнена на старте. Постоянная строка цели/обучения — прямое требование D-006/D-009. |
| loop/balance | `4` | Усиливает шаги «убежище/выживание/люди/производство/торговля/оборона/рост» — делает их наблюдаемыми, не меняя симуляцию и баланс. Дублирования с панелью O нет (O — список, HUD — одна текущая строка). |
| ux/clarity | `4` | Одна строка 22 px, зелёный текст/жёлтый баннер, состояния переключаются однозначно, F9 без перезапуска и без потери состояния мира. Минус: на окне 640×400 ширина карты ~256 px, поэтому длинные подсказки шага обучения режутся `clip_text` без «…» (видно только «ОБУЧЕНИЕ 2/7: Убежище · 3 —»). |

## code

```text
[minor] godot/ui/ascii_view.gd:1313-1327 — _hud_step_text склеивает title + " · " + hint целиком,
  кноб tutorial_hint_clip_chars (40–120, default 100, §4.1, живёт в ascii_view.gd) не реализован.
  Сценарий: окно 640×400, карта 256 px (~30 символов), шаг обучения «Убежище» — Label.clip_text
  обрезает «3 — стена (2 камня), 5 — дверь, 6 — пол; построить 5 клеток» до «…Убежище · 3 —» без
  многоточия; игрок не видит клавиши. Альтернатива: обрезать hint до 100 символов с «…» в
  _hud_step_text (или явно зафиксировать в DECISIONS, что обрезка только по ширине окна).
[minor] godot/ui/ascii_view.gd:121 — _sim ослаблен с NeonDepths до Object (и setup(sim: Object))
  ради FakeSim в selftest_hud. Потеряна проверка типов bound-методов (ui_text/get_language/
  get_status) на этапе парсинга; риск: опечатка в имени метода проявится только в рантайме
  как тихий возврат ключа. Альтернатива: оставить NeonDepths (FakeSim наследовать/приводить
  нельзя) либо дублировать методы через duck-typed helper с явным has_method — что уже сделано,
  так что это осознанный компромисс, не блокер.
[minor] godot/ui/selftest_hud.gd:367-550 — тесты не покрывают: (а) HUD шага обучения в en
  (проверка 0 кириллицы после F9 идёт на goal_status с выключенным обучением); (б) ветку
  алертов/event_pending в en (ui.alert.*, ui.menu.event_people/importance, ui.menu.accept/decline);
  (в) смену цвета _hud_label на жёлтый при баннере и возврат к зелёному после истечения
  GOAL_NOTICE_MS (проверяется только текст и until_ms). Ключи в locales/en.json есть, так что
  это дыры теста, а не поломка.
[minor] tasks/evidence/M47-UI-HUD-01.worktree.build.log:3 — build снят в build/debug, а не в
  build/tasks/M47-UI-HUD-01, и в evidence нет лога `bash scripts/check-godot.sh` (первая часть
  checks.test). Дифф — GDScript, поэтому C++-сборка не показательна, а selftest_hud работает на
  FakeSim и не загружает GDExtension; факт загрузки расширения подтверждается только старым
  логом M47-UI-START-01. Не блокер для этого диффа, но при закрытии DoD нужен свежий
  check-godot.log после финального merge (src/main.cpp сейчас параллельно правит LOOP-агент).
[minor] godot/ui/selftest_hud.gd:89-107 — FakeSim читает locales/*.json по путям относительно
  res:// (../locales/...), а не через bound ui_text(); тест упадёт, если запущен из другого
  layout/экспортированной сборки. Для CI из корня репозитория это ок, но привязка к cwd хрупкая.
зона: ok (godot/ui/ascii_view.gd, godot/ui/selftest_hud.gd + обязательные логи tasks/evidence/**)
тесты: ok (72 проверки, rc 0; не хватает en-обучения, алертов/событий в en, цвета/таймера баннера)
риски:
  - при переводе текстов панелей/меню дальше в en нужно помнить, что _kv_line паддит метку
    до 12 символов: более длинные английские подписи сдвинут колонку значений (сейчас max 12).
  - _tr_cache хранит перевод на языке _ui_language; если когда-нибудь язык поменяется в обход
    get_status()["language"]/get_language(), кэш не очистится до следующего set_panels_status —
    сейчас все пути идут через sim.set_language, так что риска нет.
  - контракт setup(sim: Object) держится на duck typing; при переименовании bound-методов в
    main.cpp HUD молча покажет ключи (ui_text вернёт ключ) — покрывается тестом только через FakeSim.
```

## design

```text
[minor] Обучение показывает полную подсказку в HUD одной строкой; на минимальном окне это
  обрезается (см. code/minor #1). Причина действовать у игрока есть: HUD прямо называет шаг,
  клавиши и прогресс p/t; решения в минуту не изменились, но исчезла «слепая» стартовая фаза.
нужность: высокая — без HUD-строки игрок после запуска не знает, что делать (проблема §1
  спеки), а панель O — одна из 18, её ещё надо найти.
игровой цикл: усиливает вход в петлю и шаги «убежище → выживание → люди → производство →
  торговля → оборона → рост» (наблюдаемость цели и шага обучения). Ничего не дублирует:
  панель O — полный список, H — чек-лист, HUD — текущая одна строка. Баланс не меняет:
  это только отображение, симуляция и цели не тронуты.
баланс: изменений нет; «одной кнопки» и тупика нет, обучение не блокирует ввод и не открывает
  модальных окон (можно игнорировать).
фан: игрок видит понятную причину действовать (шаг с клавишами + прогресс цели), F9 даёт
  доступ к английскому без перезапуска; 8-секундный баннер награждает за выполнение.
  Ручного «решения» HUD не добавляет — это правильно, он не должен спорить с панелями.
упростить: kGoalCount/списки целей уже разделены с C++; в selftest можно убрать дублирующие
  FALLBACK_RU/EN словари (20 ключей) или оставить только для сценария «каталог locales/ отсутствует».
выбросить: нечего — дифф закрывает ровно §5.2/§7.17/§7.21/§7.22; вынос стартового экрана и
  перевода панелей в отдельные задачи сделан правильно.
```

## verdict

`approve`

## actions

1. В `godot/ui/ascii_view.gd` реализовать кноб `tutorial_hint_clip_chars` (100): обрезать `hint` в `_hud_step_text` до N символов с «…» и добавить в `selftest_hud.gd` проверку обрезки длинной подсказки (например, `tutorial.people.hint` в en) на ширине 640 px.
2. Дополнить `godot/ui/selftest_hud.gd`: HUD шага обучения в `en` (0 кириллицы), статус с `event_pending=true` и алертами (`ui.alert.*`, `ui.menu.event_people/importance`, `ui.menu.accept/decline`) в `en`, а также проверку, что `_hud_label` получает жёлтый `font_color` при баннере и возвращается к зелёному после `GOAL_NOTICE_MS`.
3. Оркестратору при закрытии задачи: обновить `tasks/M47/ui_hud.yaml` (`state: done`, `evidence:` на `tasks/evidence/M47-UI-HUD-01.worktree.{build,godot}.log`, `critic: {verdict: approve, report: tasks/reviews/M47-UI-HUD-01.b302c79.md}`) и долить в evidence лог `bash scripts/check-godot.sh` после финального merge правок `src/main.cpp` (LOOP-агент), т.к. текущий `selftest_hud.gd` использует FakeSim и не проверяет загрузку GDExtension.

## evidence

- `tasks/evidence/M47-UI-HUD-01.worktree.build.log` — rc 0, `cmake --build build/debug --target neon_depths` (только предупреждение линкера о дублирующихся библиотеках).
- `tasks/evidence/M47-UI-HUD-01.worktree.godot.log` — rc 0, `godot --headless --path godot -s res://ui/selftest_hud.gd`, `SELFTEST perf: ascii_view refresh=0.179 ms/frame (1000 residents, budget 1.0 ms)`, `SELFTEST OK: 72 checks passed (HUD, locale, F9, layout, perf)`, строк ERROR/SCRIPT ERROR в выводе нет.
- Проверки заново не запускались: evidence снят после правок (23:01, коммит 23:02:58) и соответствует диффу; shell-инструмент в этой сессии ограничен только чтением (`git diff/log/show/status`, `ls`, `cat`).
- Кросс-проверка соседних задач без перезапуска: `tasks/evidence/M47-UI-PANELS-01.worktree.godot.log` (23:02:01) — `SELFTEST OK: 409 checks passed (18 panels, 1000 residents, 60 milestones)` на том же worktree с новым `ascii_view.gd`; `tasks/evidence/M47-UI-START-01.worktree.godot.log` (23:00:08) — `SELFTEST OK: 144 checks passed`, включая проверки HUD-строки `ОБУЧЕНИЕ 1/7` и F9 на старте (поле `_hud_label` читается безопасно через `get`, не ломает старый тест).
- Сверка с кодом вне зоны: `godot/ui/main.gd:455-489` (`get_language/set_language/toggle_language`, prefs через `START_SCREEN_SCRIPT.write_language_pref`), `godot/ui/panels.gd:233` (`invalidate_caches`) и `:1932` (`help.language`), `src/main.cpp:2057-2097` (`set_language`/`ui_text`), `:2499-2544` (`evaluate_milestones`, `goal_notice_seq_`), `:7349,7568-7611` (load: `setup_milestones()`, затем `refresh_progress_arrays()`), `:6763` (`status["language"]`).
