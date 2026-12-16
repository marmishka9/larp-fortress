# Critic report — `M47-UI-WORKSTATUS`

- task: `M47-UI-WORKSTATUS`
- commit: `158061eb` (критикуемый коммит `158061eb3de57a3364d91daea2df012a61085eb4`)
- zone: `["godot/ui/panels.gd", "godot/ui/selftest_panels.gd"]`
- date: `2026-12-17`
- critic: `critic`

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | `панель K и/или правое меню показывают blocked/unreachable/idle из get_status с прочерком при отсутствии ключа` | выполнено (с оговоркой по локали) | `godot/ui/panels.gd:1148-1165`: в `_text_jobs` добавлены строки `sc_jobs_created` (`ui.jobs.created`), `sc_jobs_blocked` (`ui.jobs.blocked`, подпись «ждут материалы» = Blocked/Materials), `sc_jobs_unreachable` (`ui.jobs.unreachable`, «нет пути» = Blocked/Unreachable), `idle_count` (`ui.jobs.idle`). Все подписи идут через `_t()`/`ui_text`, значения — через `_num_text()`, который при отсутствии/`null`/чужом типе статус-ключа возвращает `DASH` (`panels.gd:1984-1997`); при наличии `ui_text` и отсутствии locale-ключа `_t()` возвращает `DASH` (`panels.gd:1054-1062`). Сейчас в `locales/ru.json`/`en.json` ключей `ui.jobs.created/blocked/unreachable/idle` нет (`locales/ru.json:485-489`, `en.json:485-489`) → в игре строки выводятся как «—  N» (прочерк-подпись + значение), без кириллицы в en. Это соответствует D-024/§7.21 и формулировке acceptance; закрывается content follow-up, см. `design [major]`. |
| 2 | `selftest_panels.gd проверяет отображение статусов и остаётся зелёным (SELFTEST OK, без SCRIPT ERROR/WARNING)` | выполнено | `godot/ui/selftest_panels.gd:781-861`: проверяются значения 5/17/3/2/1/4 и `dig_count`; отсутствие locale-ключей в текущих locales → подпись `DASH` и 0 кириллицы в ru (строки 804-813); отсутствие статус-ключей (`_sample_status()` без `sc_jobs*`, строки 148-175, 814-823) → прочерк в значении всех 6 строк; инъекция ключей `ui.jobs.*` в `FakeSim._texts` → подписи ru и en через `_t()`/`ui_text`, en без кириллицы (строки 824-854); ключи затем вычищаются из таблиц `FakeSim` (855-861). Evidence `tasks/evidence/M47-UI-WORKSTATUS.worktree.godot.log`: `rc: 0`, `SELFTEST OK: 441 checks passed (18 panels, 1000 residents, 60 milestones)`, без `SCRIPT ERROR`/warning. Перезапуск не делал — лог зелёный и снят на этом коммите. |
| 3 | `новые ключи документированы в docs/STATUS.md при следующей синхронизации; UI-строка не ломает 18 панелей` | частично | 18 панелей не сломаны: evidence `441 checks passed (18 panels…)`, в selftest остаётся цикл по PANEL_ORDER (строки 863-880), `_body_lines` панели K теперь 11+ строк и проверяется `>= 11` (строка 796), scroll-тесты на структуру K не опирались. Документация `docs/STATUS.md` по условию задачи отложена «до следующей синхронизации», ключей `ui.jobs.*` пока нет ни в одном locale (`grep` по `locales/` даёт только `queued/completed/digs/hint_*`). |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | Код `_text_jobs` минимальный, в общем стиле панелей; прочерк при отсутствии locale-ключа и статус-ключа корректен (`_t`/`_num_text`), запись `sc_jobs_created`/`sc_jobs_blocked`/`sc_jobs_unreachable`/`idle_count` совпадает с ключами `get_status` из `M47-MAIN-WORK`. Минус — до добавления locale-ключей игрок видит 4 неотличимых числа без подписей. |
| tests | 3 | Покрыты все заявленные аспекты (значения, прочерк статус-ключа, прочерк locale-подписи, ru/en с инъекцией ключей, 0 кириллицы), но тест жёстко зашивает **временное отсутствие** ключей в реальных `locales/*.json`: `begins_with(DASH)` и `not _has_cyrillic` для строк 1/3/4/5 (строки 804-813). Это бомба замедленного действия — content follow-up с добавлением ключей сделает selftest красным. |
| zone | 5 | `git show 158061e --stat`: `godot/ui/panels.gd` (+9), `godot/ui/selftest_panels.gd` (+87), `tasks/evidence/M47-UI-WORKSTATUS.worktree.godot.log` (+13, лог исполняющего проверку). Контракты, схемы, соседние зоны, `locales/` не тронуты, новых зависимостей нет. |
| need | 4 | Закрывает acceptance #4 `M47-WORK-FOLLOWUP` в UI: игрок видит created/blocked/unreachable/idle вместо того, чтобы считать застрявшие назначения выполненными; панель K уже была готова принимать эти ключи. Без locale-ключей ценность урезана до четырёх чисел-прочерков. |
| loop/balance | 4 | Усиливает шаг «построй/добудь»: сигнал «нет пути» и «ждут материалы» разный, что прямо закрывает major из ревью `M47-MAIN-WORK`; механика и баланс не меняются, бот и симуляция не затронуты. |
| ux/clarity | 2 | На HEAD в реальном ru/en подписи новых строк — `—` (`ui.jobs.*` ключей нет), а `М47-UI-PANELS-01` запрещает русский фолбэк при доступном `ui_text`; до content follow-up в панели K висят четыре безымянных числа подряд (`—  17`, `—  2`, `—  1`, `—  4`). Как только ключи добавят — станет ясно и понятно, но текущее состояние панели хуже, чем до диффа. |

## code

```text
[major] godot/ui/selftest_panels.gd:804-813 — тест фиксирует отсутствие
  ключей в реальных locales/*.json (строки 1/3/4/5 должны начинаться с DASH и
  не содержать кириллицы). Сценарий: content follow-up добавляет
  `ui.jobs.created/blocked/unreachable/idle` в `locales/ru.json` и `en.json` →
  `FakeSim._load_locale()` подхватит их, `_t()` вернёт «создано»/«ждут
  материалы»/… → `begins_with(DASH)` провалится, а ru-строки законно станут
  кириллическими и `not _has_cyrillic` тоже упадёт; CI станет красным на
  пустом месте, а чинить придётся в чужой (уже закрытой) задаче. Исправить
  сейчас: для новых строк принимать либо `label == DASH`, либо
  ожидаемый перевод (`_texts["ru"]/["en"]["ui.jobs.created"]` и т.п.);
  отсутствие кириллицы проверять только в en / только когда ключа нет;
  проверку «сырой ключ не выводится» оставить (`find("ui.jobs.") == -1`).

[major] (follow-up, не блокер зоны) locales/ru.json:485-489, en.json:485-489 —
  ключей `ui.jobs.created`, `ui.jobs.blocked` («ждут материалы»/«waiting for
  materials»), `ui.jobs.unreachable` («нет пути»/«no path»),
  `ui.jobs.idle` («простаивают»/«idle») нет, а при доступном `ui_text`
  панель честно печатает `—` вместо русских фолбэков (`panels.gd:1054-1062`,
  D-024/§7.21). Сценарий: игрок открывает K и видит четыре безымянных числа
  подряд, не понимая, где «создано», где «ждут материалы», где «нет пути» и
  где «простаивают»; сигнал застрявших работ (acceptance #4
  M47-WORK-FOLLOWUP) фактически не читается, пока ключей нет. Это не
  blocker этой задачи: зона — только `godot/ui/**`, acceptance прямо
  допускает «прочерк при отсутствии ключа», фолбэк по-русски в en нарушил бы
  §7.21. Нужна отдельная content-задача (writes locales + docs/STATUS.md
  синхронизация), запущенная до закрытия M47, иначе ценность UI-строки = 0.

[minor] tasks/evidence/M47-UI-WORKSTATUS.worktree.godot.log — содержимое по
  формату README (task/check/command/cwd/date/rc, tail 40) и зелёное, но имя
  `.worktree` при наличии коммита; для закрытия положить/переснять под
  `tasks/evidence/M47-UI-WORKSTATUS.158061eb.godot.log` (как просит
  `tasks/reviews/M47-MAIN-WORK.070b2d10.md` [major] по именованию evidence).
  Старый лог не править.

[minor] tasks/M47/ui_work_status.yaml — на момент коммита `state: draft`, нет
  `evidence` и `critic.verdict/report`; это ожидаемо до решения критика, но
  оркестратору при переводе в review/done дозаполнить (аналогично
  `tasks/M47/main_work.yaml`, где поля уже заполнены).

[minor] godot/ui/panels.gd:1157-1159 — фолбэки `_t()` для новых строк
  («ждут материалы», «нет пути», «простаивают») используются только в
  сценарии без bound `ui_text` (старый sim/самотест). Это согласуется с
  M47-UI-PANELS-01/D-024, но имена ключей в коде и в `docs/STATUS.md` нигде
  не зафиксированы списком — content-задаче брать имена строго из
  `panels.gd:1153,1157-1159` (`ui.jobs.created`, `ui.jobs.blocked`,
  `ui.jobs.unreachable`, `ui.jobs.idle`).

зона: ok — только `godot/ui/panels.gd`, `godot/ui/selftest_panels.gd`,
  `tasks/evidence/M47-UI-WORKSTATUS.worktree.godot.log`; контракты/схемы/
  соседние зоны не тронуты, `locales/**` не правились (правильно).
тесты: покрыты значения, отсутствие статус-ключей (прочерк), отсутствие
  locale-ключей (прочерк), ru/en через инъекцию, 0 кириллицы в en; не хватает
  устойчивости к появлению ключей (см. [major]) и явной проверки «сырой ключ
  `ui.jobs.` не попал в текст» (сейчас косвенно через DASH/кириллицу).
риски: (1) selftest упадёт при добавлении ключей content-задачей — [major];
  (2) до content follow-up у панели K четыре неотличимых числа — [major];
  (3) если content добавит ключи только в один из ru/en, тест на ru/en после
  исправления [major] это поймает, но сейчас — нет; (4) порядок строк K
  закреплён индексами в selftest (0..5) — перестановка строк в
  `_text_jobs` потребует правки теста, что приемлемо, но стоит помнить.
```

## design

```text
[major] панель K без locale-ключей — четыре безымянных числа «— 17 / — 2 /
  — 1 / — 4» подряд: игрок не может отличить «нет пути» от «ждут
  материалы» и «простаивают», то есть главный сигнал follow-up (застрявшие
  назначения) не доходит; выглядит как баг/пустая панель, а не как статус.
  Не блокер по acceptance (зона не включает locales, D-024 требует прочерк, а
  не русский фолбэк в en), но закрывать content-задачей немедленно.
  Альтернатива: в content-задаче добавить 4 ключа в оба locale-файла и
  синхронизировать docs/STATUS.md; до этого в игре — осознанно принять
  «—» или временно не выкатывать строки (второе хуже — прячет данные).

[minor] подписи «простаивают» (idle_count) и «ждут материалы»
  (sc_jobs_blocked) — хорошее разделение сигналов; уточнить в content-задаче,
  что `sc_jobs_blocked` — это Blocked/Materials, а не сломанное назначение,
  чтобы перевод en не превратился в общее «blocked».

нужность: высокая — закрывает acceptance #4 M47-WORK-FOLLOWUP и даёт игроку
  причину вернуться к стройке: он видит, что приказ создан, завершён,
  застрял без материалов или без пути, а не «жители тупят». После
  добавления ключей фича окупается полностью; без ключей — половина ценности
  (данные есть, но неподписаны).
игровой цикл: усиливает шаг «добудь → построй» (обратная связь по
  назначениям и простоям); ничего не дублирует — просто выводит уже
  существующие поля get_status в панель K. Новых механик и кнопок не вводит.
баланс: не затронут — только чтение Dictionary статуса, никаких лимитов,
  цен и автоназначений; счётчики не влияют на симуляцию.
фан: нейтрально-положительно: меньше «кликнул — тишина», понятная причина
  действовать (разблокировать/подвести материалы/снять назначение); решений
  в минуту не прибавляет, но снижает фрустрацию от простоя.
упростить: в диффе уже минимум — одна функция `_text_jobs` (+5 строк в
  прод-коде) и тест; срезать нечего. Основная цена — не код, а необходимость
  согласованно завести 4 ключа в ru/en и не зашить их отсутствие в selftest.
выбросить: нечего; панель K — естественное место для этих данных, отдельного
  экрана/меню не нужно. Отдельный кандидат на будущее — не дублировать те же
  счётчики в правом меню, пока K читается по хоткею.
```

## verdict

`approve`

Условия: в `code`/`design` нет `blocker`; acceptance #1–#2 выполнены, #3 —
частично ровно в той части, которую задача сама отложила («при следующей
синхронизации»). Открытые `[major]` (хрупкий selftest при добавлении ключей и
отсутствие locale-ключей `ui.jobs.created/blocked/unreachable/idle`) оркестратор
обязан закрыть отдельными задачами до закрытия M47: правка теста — в зоне
`godot/ui/**`, ключи + `docs/STATUS.md` — content-задача.

## actions

1. Coder (зона `godot/ui/selftest_panels.gd`) до content-задачи: убрать
   зависимость теста от отсутствия ключей в реальных `locales/*.json` — для
   строк 1/3/4/5 принимать `label == DASH` **или** ожидаемый перевод
   (`ui.jobs.created/blocked/unreachable/idle` из ru/en-таблицы), проверять
   `not _has_cyrillic` только для en и отсутствие сырого `ui.jobs.` в тексте;
   иначе добавление ключей сломает `SELFTEST OK`.
2. Content (follow-up задача, зона `locales/**` + `docs/STATUS.md`): добавить в
   `locales/ru.json` и `locales/en.json` в одинаковом порядке ключи
   `ui.jobs.created` («создано»/«created»),
   `ui.jobs.blocked` («ждут материалы»/«waiting for materials»),
   `ui.jobs.unreachable` («нет пути»/«no path»),
   `ui.jobs.idle` («простаивают»/«idle») рядом с `ui.jobs.queued/completed`
   и отразить их в следующей синхронизации `docs/STATUS.md`; прогнать
   `selftest_panels.gd` (ожидается 0 кириллицы в en и подписи вместо «—» в ru)
   и приложить evidence.
3. Оркестратору: дозаполнить `tasks/M47/ui_work_status.yaml` при переводе в
   review/done (`state`, `evidence` с логом под именем
   `tasks/evidence/M47-UI-WORKSTATUS.158061eb.godot.log` или записью
   `worktree`, `critic.verdict: approve`,
   `critic.report: tasks/reviews/M47-UI-WORKSTATUS.158061eb.md`) и явно
   поставить content-задачу из действия 2 в очередь до закрытия M47.

## evidence

- `tasks/evidence/M47-UI-WORKSTATUS.worktree.godot.log` — `check: godot`,
  `rc: 0`, `SELFTEST OK: 441 checks passed (18 panels, 1000 residents, 60
  milestones)`, без `SCRIPT ERROR` (взято из evidence, перезапуск не делал).
- `git show 158061e --stat` — `godot/ui/panels.gd` (+9),
  `godot/ui/selftest_panels.gd` (+87),
  `tasks/evidence/M47-UI-WORKSTATUS.worktree.godot.log` (+13).
- `git show 158061e -- godot/ui/panels.gd godot/ui/selftest_panels.gd` — дифф
  `_text_jobs` и блока M47-UI-WORKSTATUS в selftest.
- `godot/ui/panels.gd:35-37, 1040-1071, 1148-1165, 1984-1997` — `_t()`/`ui_text`,
  прочерк при отсутствии ключа, `_num_text` с `DASH`, строки панели K.
- `godot/ui/selftest_panels.gd:39-41, 62-114, 148-175, 781-861, 863-883` —
  FakeSim с реальными locales, `_sample_status` без `sc_jobs*`, проверки
  значений/прочерка/ru-en инъекции/18 панелей.
- `locales/ru.json:485-489`, `locales/en.json:485-489` — ключей `ui.jobs.created/
  blocked/unreachable/idle` нет (только `queued/completed/digs/hint_*`).
- `tasks/M47/ui_work_status.yaml` — цель, зона, acceptance #1–#3; `state: draft`,
  `critic`/`evidence` ещё не заполнены.
- `tasks/M47/main_work.yaml` — зависимость `depends_on: ["M47-MAIN-WORK", …]`,
  поля `state: done`, `evidence`, `critic.report` заполнены.
- `tasks/reviews/M47-MAIN-WORK.070b2d10.md` — ключи `sc_jobs_blocked`/
  `sc_jobs_unreachable`/`idle_count`, требование разных подписей
  «ждут материалы»/«нет пути», замечания о формате evidence.
- `docs/design/DECISIONS.md:126-128, 274-282` — D-024/§7.21: отсутствующий
  ключ → прочерк, тела T/I/L hardcoded ru, 15 переводимых панелей и
  заголовки всех 18.
