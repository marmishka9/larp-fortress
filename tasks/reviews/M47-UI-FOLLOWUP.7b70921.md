# Critic report — `M47-UI-FOLLOWUP`

- task: `M47-UI-FOLLOWUP`
- commit: `7b70921` (`M47-UI-FOLLOWUP: compose cache, minimap invalidation, page=0 guard, selftest Tab/resize/perf`)
- zone: `godot/ui/**`
- date: `2026-12-16`
- critic: `critic`

Проверен дифф `7b70921` (`git show --stat`: `godot/ui/ascii_view.gd`, `godot/ui/panels.gd`,
`godot/ui/selftest_panels.gd`, плюс два evidence-лога в `tasks/evidence/`; 5 файлов,
+496/−23). Evidence взят из `tasks/evidence/M47-UI-FOLLOWUP.worktree.{build,godot}.log`:
`build` — `rc: 0`, хвост линковки 584/584; `godot` — `rc: 0`,
`SELFTEST metrics: body_h=801.00 line_h=22.00 font_h=19.00 page=36`,
`SELFTEST perf: residents 1000 cached=362.0 us/frame, full_compose=1695.3 us/frame, speedup=4.7x`,
`SELFTEST OK: 306 checks passed (18 panels, 1000 residents, 60 milestones)`, без WARNING/ERROR/ObjectDB leak.
Тесты и Godot заново не запускал: evidence зелёный, снят после правок, команда совпадает с задачей.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | selftest_panels.gd: кейсы Tab/Shift+Tab (`_cycle_panel` меняет active по PANEL_ORDER и сбрасывает `_scroll`), `active_title()` при открытой/закрытой панели, ресайз окна (holder 1440x200 -> `_visible_lines()` и `page*line_h <= label.size.y`) | выполнено | `godot/ui/selftest_panels.gd:304-312` — `active_title()` закрытой/открытой панели и `1/18` в подсказке; `:314-350` — Tab/Shift+Tab (active `jobs`/`residents`, сброс `_scroll`, обе обёртки по кругу, непустое тело/заголовок); `:413-475` — ресайз 1440×200 (`small_page < big_page`, `page*line_h <= body_h`, `_body_layout_ready`, строк в Label <= page), крошечное 1440×60 (`page==0`, пустой Label, `0*line_h <= body_h`) и возврат 1440×900. В evidence 306 checks passed. |
| 2 | панель U на 1000 жителях: `_compose` закэширован по дешёвому ключу (tick/длина/камера) и замер приложен | выполнено | `panels.gd:683-703` — для `residents`/`milestones` сверяется `_text_key`, при совпадении `_compose` не вызывается; `panels.gd:711-745` — ключ включает панель, tick, срез, camera_x/y, длину массива, `_points_stamp`, скаляры `sc_*` (для O — длины/stamp текстов и флагов + `sc_milestones_done`); `selftest_panels.gd:352-411` — замер cached vs full и проверки обновления строк при смене позиций/флага; evidence: `cached=362.0 us/frame`, `full_compose=1695.3 us/frame`, `speedup=4.7x`. |
| 3 | кэш миникарты сбрасывается при смене состояния; panels.gd:725-732 безопасно при `body_h < line_h`; шапка selftest_panels.gd актуализирована | выполнено | `panels.gd:226-241` — `invalidate_caches()` чистит `_compose_*` и все поля `_minimap_*`; `panels.gd:192-195` — `setup()` зовёт его; `ascii_view.gd:679-684, 1436-1443` — Shift+L и меню load зовут до `load_demo()`; `panels.gd:1450-1463` — ключ мини-карты добавляет seed, длины и отпечатки residents/raiders; тесты `selftest_panels.gd:283-302` (смена позиций при том же тике, seed, `setup` чистит `_minimap_cache`). `panels.gd:909-919` — `page=0` при `body_h < line_h` или `line_h<=0`, `_apply_window` при `page=0` не пишет строки (`:857-871`), `_update_hint` безопасен (`:896-898`); тест 1440×60 в `:443-461`. Шапка `selftest_panels.gd:1-31` описывает новые кейсы. |
| 4 | headless-прогон без SCRIPT ERROR/WARNING/ObjectDB leak; 18 панелей smoke, назначения/зум и main.gd целы | выполнено | `M47-UI-FOLLOWUP.worktree.godot.log`: `rc: 0`, 306 checks, только banner/metrics/perf/OK, без WARNING/ERROR/leak; `main.gd` в диффе отсутствует; `ascii_view.gd` изменён только двумя вызовами `panels.invalidate_caches()` на путях загрузки (назначения/зум не тронуты). В evidence нет отдельного лога `scripts/check-godot.sh`, хотя `checks.test` его включает — см. code/minor. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | Все три действий `M46-UI-01.d822327` закрыты по существу: compose-кэш U/O с ключом и сбросом на toggle/close/cycle/setup/invalidate (`panels.gd:383-460, 683-745`), мини-карта с seed/отпечатками и явной инвалидацией на load (`panels.gd:1439-1495`, `ascii_view.gd:679-684, 1436-1443`), `page=0` без обрезки (`panels.gd:857-871, 909-919`), готовность layout по `_process` + факту высоты Label (`panels.gd:465-499`), позиция N/18 в hint (`:889-902`). Остались краевые мелочи ключа (см. minor), не ломающие игру. |
| tests | 4 | 306 проверок: Tab/Shift+Tab с обёртками и сбросом scroll, `active_title`, hint `1/18`, кэш мини-карты (позиции при том же тике, seed, setup), кэш compose U/O + замер + обновление строк, ресайз 1440×200/1440×60/возврат, прежние 18 панелей/1000 жителей/60 целей/клик/PgDn. Минусы: perf-проверка — один замер wall-clock без медианы (флейкует на шумной CI), `invalidate_caches()` для compose проверен только косвенно через `setup`. |
| zone | 5 | Код только `godot/ui/{panels,selftest_panels,ascii_view}.gd` (`godot/ui/**`); контракты, схемы, CMake, `main.gd` не тронуты. `tasks/evidence/**` в коммите — штатные логи проверок этой задачи, не правка чужой зоны. |
| need | 4 | Задача — follow-up по действиям прошлого ревью: убирает реальную цену кадра на 1000 жителях (1695→362 us), чинит возможный stale-кэш после load/смены позиций и обрезку строки в крошечном окне, добавляет навигационный ориентир N/18 и антирегрессионные тесты. Без этого U/O на росте населения и после load могли бы подвисать/показывать старое. |
| loop/balance | 4 | Экономику/симуляцию не меняет. В петле усиливает шаг «осмотри колонию → действуй»: полный список 1000 жителей дёшев в покое, Tab-листание 18 панелей с позицией, клик-центрирование сохранено. |
| ux/clarity | 4 | Подсказка «N/18 · 1–N/M · Esc» даёт позицию при Tab; в окне ниже строки ничего не обрезается наполовину (page=0); hint в крошечном окне показывает только «N/18 · Esc» (без диапазона) — приемлемо, т.к. строк всё равно не видно. |

## code

```text
[blocker] нет.

[major] нет.

[minor] godot/ui/panels.gd:765-774, 1450-1463 — `_points_stamp` каждый кадр
          проходит по всем residents/raiders (O(n)), поэтому «дешёвый ключ»
          на 1000 жителях всё равно стоит 362 us/frame и растёт линейно (5k
          жителей ~1.8 ms только на ключ). Отпечаток нужен только чтобы
          поймать смену позиций при том же тике (load/телепорт), а load уже
          явно зовёт invalidate_caches(). Вариант: отпечаток считать только
          при смене tick/длины/seed, либо брать ревизию состояния из sim
          (контракт не менять — достаточно локального кэша `(tick, len)` +
          invalidate_caches на load); 31-битный хеш теоретически коллизирует,
          но на практике вероятность мала.

[minor] godot/ui/panels.gd:749-760 — `_scalar_key` для int/bool/float/string
          может дать одинаковый ключ при разном типе: `sc_residents = 1000`
          (int) и `"1000"` (String) дают "1000", а `_num_text` для String
          печатает «—». Смена типа в статусе (мост/мод/тест) даст cache-hit
          и оставит старый текст. Дёшево: добавить `str(typeof(value))` в
          ключ или форматировать значение так же, как `_num_text`.

[minor] godot/ui/selftest_panels.gd:359-371 — perf-проверка — один замер
          wall-clock за 50/10 итераций; на загруженной CI-машине возможен
          ложный SELFTEST FAIL. Лучше медиана из 3 прогонов и порог с запасом
          (например, cached*2 < full), печать замера оставить.

[minor] godot/ui/selftest_panels.gd:295-302 — проверено, что setup() чистит
          `_minimap_cache`, но нет прямой проверки, что `invalidate_caches()`
          сбрасывает `_compose_valid`/`_compose_key` и следующий
          `update_status` пересобирает тело U/O. Плюс путь Shift+L/меню load
          в ascii_view.gd тестом не покрыт (только код).

[minor] tasks/M47/ui_followup.yaml — `state: draft`, нет полей `evidence`,
          `critic`, `batch`; в evidence нет лога `scripts/check-godot.sh`
          (хотя `checks.test` его включает), логи названы `*.worktree.*` при
          наличии коммита `7b70921`. Для закрытия обновить yaml и прогнать
          `validate-tasks.sh --strict` / `zone-check.sh`. Код это не блокирует.

зона: ok — код только godot/ui/** (`panels.gd`, `selftest_panels.gd`,
      `ascii_view.gd`); `tasks/evidence/**` — логи проверок, контракты/схемы/
      CMake/`main.gd` не тронуты.
тесты: 306 проверок, покрывают все пункты acceptance; нет отдельного теста на
      `invalidate_caches()` для compose и на путь load из ascii_view; perf-тест
      тайминговый (см. minor).
риски: (а) O(n)-отпечаток в ключе на каждый кадр при росте населения;
      (б) возможный ложный cache-hit при смене типа скаляра; (в) perf-assert
      может флейкать на CI; (г) yaml/evidence надо дочистить при закрытии.
```

## design

```text
[blocker|major] нет.

[minor] Кэш U/O закрывает деградацию кадра, но цена ключа (проход по 1000
  точкам) всё ещё линейна. Сценарий: 5–10k жителей + открытая панель U в
  слабом CPU — 2–4 ms/кадр только на сверку ключа, хотя текст не меняется.
  Альтернатива: привязать ключ к tick/seed/длине + явный invalidate_caches()
  на load/телепорт (уже есть), а отпечаток точек — только как запасной путь
  при смене tick или по запросу. Не блокер на 1000 жителях (замер 362 us).

нужность: высокая. Это не новая механика, а закрытие реальных дефектов
  прошлого ревью: perf панели U на 1000 жителях, stale-кэш мини-карты после
  load/смены позиций, безопасный page=0 для крошечного окна, навигационный
  ориентир N/18 и антирегрессионные тесты.
игровой цикл: усиливает шаг «осмотри колонию → действуй» — полный состав
  жителей/целей читается без просадки кадра и stale-данных, Tab-листание 18
  панелей стало предсказуемым (N/18). Экономику/стройку/оборону не дублирует.
баланс: вне баланса — чисел симуляции/экономики дифф не меняет; меняется
  только стоимость отрисовки UI.
фан: UI-задача, решений в минуту не добавляет и не должна. Руками: Tab-листать
  панели, видеть позицию N/18, кликать жителя; само: кэш текста/мини-карты,
  пересчёт окна после layout/ресайза.
упростить: ключ compose можно не читать точки каждый кадр при неизменном
  tick/длине (load всё равно инвалидирует явно); `_scalar_key` привести к
  типам `_num_text`, чтобы не плодить второй формат скаляров.
выбросить: нечего — дифф компактный, мёртвого кода нет; `_process` включается
  только на 2 кадра после ресайза/показа.
```

## verdict

`approve`

Все пункты acceptance выполнены и подтверждены зелёным evidence (`rc: 0`, 306 checks, `cached=362.0 us/frame` vs `full_compose=1695.3 us/frame`, без warning/error/leak), зона соблюдена, контракты не тронуты. Замечания — только `minor` (линейный отпечаток ключа, текстовый ключ типов, тайминговый perf-assert, дочистка task yaml/evidence), закрытию не мешают.

## actions

1. Обновить `tasks/M47/ui_followup.yaml` при закрытии: `state`, `evidence` на
   `tasks/evidence/M47-UI-FOLLOWUP.worktree.build.log` и
   `tasks/evidence/M47-UI-FOLLOWUP.worktree.godot.log`, `critic.verdict: approve`,
   `critic.report: tasks/reviews/M47-UI-FOLLOWUP.7b70921.md`; приложить лог
   `scripts/check-godot.sh` и прогнать `scripts/validate-tasks.sh --strict` +
   `scripts/zone-check.sh tasks/M47/ui_followup.yaml <baseline>`.
2. В `godot/ui/panels.gd:749-760` добавить тип значения в `_scalar_key`
   (или форматировать через логику `_num_text`) и в `selftest_panels.gd`
   добавить тест `invalidate_caches()`: после кэш-хита U вызвать
   `panel.invalidate_caches()`, проверить `not panel._compose_valid` и что
   следующий `update_status` пересобирает строки; плюс кейс смены типа
   `sc_residents` int→String не даёт stale-текста.
3. Сделать perf-проверку в `selftest_panels.gd:359-371` устойчивой (медиана из
   3 прогонов, порог `cached_us * 2.0 < full_us`, печать сохранить) и
   зафиксировать в комментарии риск O(n)-отпечатка при росте населения
   (пересчитывать `_points_stamp` только при смене tick/len/seed либо по
   `invalidate_caches()`).

## evidence

- `git show --stat 7b70921` — 5 файлов: `godot/ui/ascii_view.gd` (+4),
  `godot/ui/panels.gd` (+245-ish), `godot/ui/selftest_panels.gd` (+209-ish),
  `tasks/evidence/M47-UI-FOLLOWUP.worktree.{build,godot}.log`.
- `tasks/evidence/M47-UI-FOLLOWUP.worktree.build.log` — `rc: 0`, хвост
  `cmake --build build/debug -j 2` (584/584, только дублирующиеся
  `ld: warning` от существующих библиотек).
- `tasks/evidence/M47-UI-FOLLOWUP.worktree.godot.log` — `rc: 0`,
  `body_h=801.00 line_h=22.00 font_h=19.00 page=36`,
  `cached=362.0 us/frame, full_compose=1695.3 us/frame, speedup=4.7x`,
  `SELFTEST OK: 306 checks passed (18 panels, 1000 residents, 60 milestones)`;
  WARNING/ERROR/leak отсутствуют.
- `godot/ui/panels.gd:192-241, 383-499, 663-786, 857-930, 1439-1511` — кэш
  compose, `_text_key`/`_points_stamp`/`_milestones_stamp`, `invalidate_caches`,
  `_schedule_layout_check`/`_process`, page=0 guard, hint N/18, ключ мини-карты.
- `godot/ui/ascii_view.gd:679-684, 1436-1443` — инвалидация кэшей на Shift+L и
  меню load.
- `godot/ui/selftest_panels.gd:1-31, 283-475` — обновлённая шапка и кейсы
  мини-карты/active_title/Tab/Shift+Tab/compose-кэш/ресайз/мини-окно.
- `scripts/validate-tasks.sh:120-146`, `scripts/ci.sh:51-89` — strict-режим
  требует `critic.report`/evidence только при `state: done`/approve без state;
  CI проверяет `SELFTEST OK`, `SELFTEST FAIL`, `SCRIPT ERROR` (регрессий не
  вносит; сама задача CI-скрипты не трогала).
