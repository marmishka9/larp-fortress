# Critic report — `M47-CULTURE-FOLLOWUP`

- task: `M47-CULTURE-FOLLOWUP`
- commit: `a669021` (дифф по зоне `src/sim/culture/**`, `tests/sim/culture/**`)
- zone: `src/sim/culture/**`, `tests/sim/culture/**`
- date: `2026-12-16`
- critic: `critic`

Проверка сделана по содержимому файлов зоны (`culture.hpp`, `culture.cpp`,
`test_culture.cpp`) и зелёным evidence-логам `worktree` (build/test/bench с
`rc: 0`, сняты 2026-12-16T21:48:19). Сборка/тесты/бенч заново не
перезапускались: `shell` в этом запуске запрещён, поэтому `git show --stat`
тоже не запускался; зона сверена по перечню файлов задачи и тому, что
`include/contracts/**` не упоминает `CultureSystem` (`grep` пуст), контракт
`include/contracts/sim.hpp` не затронут. Evidence взят из
`tasks/evidence/M47-CULTURE-FOLLOWUP.worktree.{build,test,bench}.log`:
build — `sim_culture sim_culture_tests`, `rc: 0` (`ninja: no work to do`),
test — `ctest -R culture`, `1/1 Test #54: culture ... Passed 0.03 sec`,
bench — фильтр `*all 1000 venues x 1000 days*`, `4.5720 ms` (best of 5,
budget 8.0 ms), 1013 assertions in 1 test case.

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | тест: мутация `set_active`/`remove_venue`/`set_tuning` между `daily_bonus(pop)` и `attendance_for_day(day, …)` не даёт сумме за день превысить `max_mood_bonus` | выполнено | Бюджет считается от зафиксированного `booked_daily_mood_` (`culture.cpp:289-342`), а не от текущего набора мест: `daily_bonus(pop)` регистрирует mood как максимум окна (`:291-298`), `ensure_day` фиксирует его в `attendance_day_daily_mood_` (`:304-318`), мутации мест/тюнинга его не трогают (`set_tuning` сознательно не клампит `attendance_used_`, `:132-138`). Тест «mutations after daily_bonus keep the day within max» (`test_culture.cpp:677-747`): `set_active(false)` → бюджет `7.5` (не `17.5`), `remove_venue` → `2.5`, `set_tuning` вниз по `mood_bonus_per_quality` → `7.5`; во всех случаях `daily + attendance == 20.0` и `<= max + 1e-4`. |
| 2 | тест: `set_tuning` вниз→вверх в один день не выдаёт бюджет дважды | выполнено | Тест «set_tuning down and up in one day does not grant twice» (`test_culture.cpp:749-786`): `daily=10`, `begin_day(5)`, выдано `5`; `max_mood_bonus=8` → `attendance_budget()==0`, `used()==0` (отчёт клампится, накопленные `5` не стёрты, `culture.cpp:344-347`); возврат `20` → `used()==5`, `remaining()==5`; `attendance_for_day(5, full)` выдаёт ровно `5`, повторный — `0`; `daily + 5 + 5 == 20`, `used <= max`. |
| 3 | дублирующий перф-тест «1000 venues … under 5 ms» переименован/сведён: O(1) `daily_bonus` отдельно и один «all 1000 venues … under budget» (best-of-5, 8 мс Debug / 20 мс ASAN) | выполнено | Старый тест переименован в «daily_bonus stays O(1) and cached» (`test_culture.cpp:280-326`), жёсткий бюджет из него убран, только printf; в зоне один перф-бюджет — «all 1000 venues x 1000 days stay under budget» (`:876-960`), best-of-5, `kBudgetMs = 8.0` Debug / `30.0` под `ASAN_ENABLED`/`TSAN_ENABLED` (`:882-888`) с комментарием про ~20.2 мс на CI. В yaml acceptance ещё стоит «20 мс ASAN» — устаревшая строка, приведена к 30 мс в действии 1; по заданию критики ожидается именно 30 мс. Bench-лог: `4.5720 ms`, `rc: 0`. |
| 4 | интеграция visitors из pop -> `attendance_for_day` -> mood и строка панели I согласованы с D-002 и M47-спекой; порядок вызова `daily_bonus(pop)` -> `attendance_for_day` зафиксирован, бюджет масштабируется по населению | выполнено (в границах зоны API) | Порядок зафиксирован в `culture.hpp:22-25,213-216`, `daily_bonus` снят с `const` и регистрирует применённый mood; сценарий из 3 стартовых мест покрыт тестом «pop visitors to attendance_for_day to mood matches M47 budget» (`test_culture.cpp:788-824`): `daily_bonus(20).mood_delta == 13.4`, `attendance_budget() == 6.6`, `visitors{7,7,6}` → `attendance_for_day(10) == 6.6`, сумма `20.0`, повтор в те же сутки `0`, новый день снова `6.6`, `pop=0`/пустая культура → `0`. Фактическая интеграция в `tick_culture` и строка панели I — зона `src/main.cpp` задачи `M47-MAIN-TRADE` (`tasks/M47/main_trade.yaml:21`), в этой зоне её быть не может. Масштабирование бюджета по населению явно **отклонено** принятым D-014 (`docs/design/DECISIONS.md:177`: «масштабировать бюджет посещаемости по населению `max × clamp(pop/16, 1, 4)` — отклонено в M47»), поэтому отсутствие масштабирования в диффе — следование решению, а не недоделка; yaml-строка устарела (действие 1). |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | Бюджет посещаемости теперь фиксируется от зарегистрированного `daily_bonus(pop)` (`booked_daily_mood_` — максимум окна) и не расширяется `set_active`/`remove_venue`/`set_tuning`; `set_tuning` вниз→вверх не забывает `attendance_used_`, отчёт клампится в геттерах; `clear()` сбрасывает новые поля (`culture.cpp:504-507`). Все вызовы в `src/` совместимы с не-`const` `daily_bonus` (`main.cpp:1915,4923,4995`), тесты компилируются. Остаётся контрактная ловушка: `daily_bonus` стал мутирующим, а логика «максимум за окно» означает, что любой будущий запрос-превью после `add_venue`/`set_active(true)` в тех же сутках поднимет `booked` и сузит бюджет следующего старта дня (не расширит, но недодаст). В текущем `src/` таких вызовов нет, поэтому не блокер. |
| tests | 4 | Добавлены требуемые тесты мутаций (`:677-747`), вниз→вверх (`:749-786`) и сценарий 13.4+6.6=20 (`:788-824`); перф сведён к одному best-of-5 8/30 мс (`:876-960`), O(1) вынесен отдельно (`:280-326`). Нет теста на повторный `daily_bonus` в том же окне после мутации (что бюджет не расширился/не поплыл) и на мутации `add_venue`/`set_quality`/`set_capacity` между `daily_bonus` и `attendance_for_day`; у O(1)-теста нет даже грубой проверки времени — регресс `daily_bonus` в O(N) пройдёт зелёным. |
| zone | 4 | Код и тесты — в `src/sim/culture/**` и `tests/sim/culture/**`; `include/contracts/**` не затронут (`CultureSystem` там не объявлен). Evidence-логи лежат в штатном `tasks/evidence/`. `git show --stat` в запуске недоступен (shell запрещён), поэтому список файлов коммита сверен косвенно; при закрытии батча интегратору стоит прогнать `zone-check`. |
| need | 4 | Закрывает конкретный дефект из `M44-CULTURE-03.6320862`: до фикса `attendance_budget()` пересчитывался от текущих мест, и при подключении посетителей в `M47-MAIN-TRADE` отключение/снос места между `daily_bonus` и начислением давал `10 + 20 = 30 > max`. Теперь инвариант «сумма mood культуры за сутки ≤ `max_mood_bonus`» закреплён кодом и тестами до интеграции. Без потребителя (сам `main.cpp` — соседняя задача) ценность пока инфраструктурная. |
| loop/balance | 3 | С потолком всё однозначно: 3 стартовых места дают `13.4 + 6.6 = 20.0`, больше за сутки культура не выдаёт; массового стека по 1000 местам нет. Перекос «одно полностью занятое место выбирает весь остаток дневного бюджета» остался, но масштабирование/распределение по населению осознанно отклонено принятым D-014 в M47 — это не дефект этой задачи. |
| ux/clarity | 4 | Заголовок однозначно описывает формулу бюджета, порядок вызова и почему выбран бюджет, а не охват `capacity/pop` (`culture.hpp:44-60`); комментарии в `culture.cpp` объясняют, почему не клампится `attendance_used_` и зачем максимум окна (`:132-138,291-298`). Небольшая шероховатость вне зоны: `src/main.cpp:4920` всё ещё называет `daily_bonus` «чистой функцией мест и населения», хотя вызов теперь побочно регистрирует `booked_daily_mood_`. В yaml acceptance остались устаревшие пункты (20 мс ASAN, масштабирование по населению). |

## code

```text
[blocker] нет.

[major] нет.

[minor] src/sim/culture/culture.cpp:289-300 — `daily_bonus(pop)` снят с `const` и
          регистрирует `booked_daily_mood_` как максимум окна. Сценарий будущей
          поломки: `M47-MAIN-TRADE` (или статус/сводка) вызовет `daily_bonus` для
          превью после `add_venue`/`set_active(true)` в тех же сутках — `booked`
          вырастет, `ensure_day` на следующем старте дня возьмёт это значение,
          и бюджет посещаемости будет занижен (вплоть до 0), хотя реально
          применённый `daily_bonus` меньше. В обратную сторону потолок не
          пробивается (`max` не даёт расширить бюджет), текущие вызовы в `src/`
          (`main.cpp:1915` в `start_demo`, `:4923` в `apply_saved_fauna_culture`,
          `:4995` в `tick_culture`) пока безопасны и с не-`const` совместимы.
          Как исправить: в `M47-MAIN-TRADE` звать `daily_bonus(pop)` один раз в
          начале суток непосредственно перед `attendance_for_day` и не звать его
          в статусе/сводке, либо завести const-превью без регистрации; заодно
          поправить устаревший комментарий `src/main.cpp:4920` («чистая функция»).

[minor] tests/sim/culture/test_culture.cpp:280-326 — тест «daily_bonus stays O(1)
          and cached» больше не утверждает ни времени, ни «cached»-свойства:
          только печатает `best_ms`. Если `daily_bonus` незаметно начнёт ходить
          по `venues_`, тест останется зелёным (единственный жёсткий бюджет зоны
          меряет `attendance_for_day`). Достаточно оставить в тесте явную
          проверку, что результат не зависит от числа мест при неизменном
          кеше/повторный вызов совпадает, или грубый (заведомо свободный)
          порядок величины, не вводя второй конкурентный бюджет.

[minor] tests/sim/culture/test_culture.cpp — нет теста на повторный
          `daily_bonus(pop)` в том же окне после мутации (`daily_bonus(20)` →
          `set_active(false)` → снова `daily_bonus(20)` → `attendance_for_day`):
          бюджет должен остаться `20 − 12.5 = 7.5`, а не пересчитаться от
          второго вызова. Также не покрыты `add_venue`/`set_quality`/
          `set_capacity` между `daily_bonus` и `attendance_for_day` (сейчас они
          безопасны, потому что бюджет уже зафиксирован, но контракт стоит
          закрепить тестом).

[minor] tasks/M47/culture_followup.yaml — acceptance расходится с принятым
          решением и кодом: «20 мс ASAN» против 30 мс в тесте (нужен запас на
          CI ~20.2 мс), «бюджет масштабируется по населению» против D-014
          (`DECISIONS.md:177`, масштабирование отклонено в M47). Плюс нет полей
          `state`, `evidence`, `critic.report`/`verdict` для закрытия по
          `--strict`. Зона оркестратора, не кодера (действие 1).

зона: ok — изменения только в src/sim/culture/** и tests/sim/culture/**;
      include/contracts/sim.hpp не тронут (`CultureSystem` в контрактах не
      объявлен). В tasks/evidence/ лежат штатные логи worktree-проверок.
      `git show --stat` не запускался (shell запрещён) — при закрытии батча
      прогнать zone-check.
тесты: ok по acceptance; не хватает (1) теста повторного `daily_bonus` после
      мутации в том же окне, (2) мутаций add_venue/set_quality/set_capacity
      между daily_bonus и attendance_for_day, (3) смысловой/временной проверки в
      O(1)-тесте `daily_bonus`. Тесты не отключались, старые функциональные
      проверки сохранены.
риски: через полгода любой новый вызов `daily_bonus` как «превью» (панель,
      сводка, отчёт) станет менять бюджет посещаемости из-за снятого `const`.
      Второй риск — `booked_daily_mood_` живёт до следующего `ensure_day`:
      если интеграция в `main` пропустит день без `attendance_for_day`/
      `begin_day`, «максимум окна» перенесёт mood прошлых суток в бюджет
      следующего (занижение, не превышение потолка). Это надо явно держать в
      тесте/коде `M47-MAIN-TRADE`.
```

## design

```text
[blocker] нет.

[major] нет.

[minor] Задача остаётся инфраструктурной до подключения в `src/main.cpp`
  (`M47-MAIN-TRADE`): тесты и API теперь честно держат «сумма mood культуры за
  сутки ≤ 20», но игрок увидит посещаемость и строку панели I только после
  интеграции. Это осознанный контракт D-002/D-014, а не повод расширять зону
  этой задачи `src/main.cpp`. Риск только процессный: если `M47-MAIN-TRADE`
  закроется без теста `13.4 + 6.6 = 20` на живом `tick_culture`, ценность
  фикса останется только в юнит-тестах.

нужность: высокая. Закрывает конкретную дыру контракта: без фиксации дневного
  mood от применённого `daily_bonus(pop)` подключение посетителей в M47
  позволяло превысить `max_mood_bonus` (10 + 20 = 30) простым отключением/
  сносом места в те же сутки, а вниз→вверх `set_tuning` — выдать бюджет
  дважды. Для интеграции это дешёвая и обязательная страховка.
игровой цикл: усиливает шаг «построй/содержи»: содержание мест и бюджет
  посещаемости теперь не позволяют стеку бонусов и штрафуют за лишние места без
  посетителей; сам шаг «построй» получит обратную связь в панели I только после
  M47-MAIN-TRADE. Петля «исследуй → добудь → построй → защити» этой задачей не
  меняется.
баланс: потолок mood культуры за сутки — `max_mood_bonus` (20), 3 стартовых
  места дают 13.4 + 6.6; 1000 мест не дают бесконечного ресурса. Перекос «одно
  полное место забирает весь остаток бюджета» остаётся, но масштабирование по
  населению и распределение mood по посетителям сознательно отложены D-014
  (иначе attendance-дельта на каждого жителя давала бы до +66 mood/сутки).
фан: новых решений в минуту задача не добавляет — это фиксация контракта и
  тесты перед интеграцией; игрок увидит эффект с посещаемостью и панелью I.
упростить: 80% ценности за 20% кода — оставить фиксацию `daily_bonus` в
  `booked` и один перф-бюджет `all 1000 venues` (уже сделано); не добавлять
  второй конкурентный бюджет для O(1)-теста, достаточно смысловой проверки.
выбросить: ничего; дублирующий перф-бюджет уже сведён, удаление чего-то ещё
  только вернёт снятые ревью M44 замечания.
```

## verdict

`approve`

## actions

Ровно 3 конкретных действия:

1. Закрыть DoD и привести yaml в соответствие с решениями (зона оркестратора):
   в `tasks/M47/culture_followup.yaml` добавить `evidence` (3 worktree-лога),
   `critic: {required: true, verdict: approve, report:
   "tasks/reviews/M47-CULTURE-FOLLOWUP.a669021.md"}`, `state: review`/`done`,
   поправить acceptance: ASAN-бюджет `30 мс` (вместо 20 мс, причина — CI
   ~20.2 мс) и заменить «бюджет масштабируется по населению» на «по D-014
   бюджет не масштабируется; интеграция visitors→attendance→mood и панель I —
   в `M47-MAIN-TRADE`»; прогнать `bash scripts/validate-tasks.sh --strict
   tasks/M47/culture_followup.yaml` и `zone-check`.
2. В `M47-MAIN-TRADE` зафиксировать порядок вызова в `tick_culture`:
   `daily_bonus(pop)` один раз в начале суток → расчёт `visitors` по живым →
   `attendance_for_day(day, visitors)` в том же тике; не вызывать `daily_bonus`
   для превью/статуса после мутаций мест и поправить устаревший комментарий
   `src/main.cpp:4920` («чистая функция» → регистрирующий дневной mood).
3. Добавить в `tests/sim/culture/test_culture.cpp` два теста:
   `daily_bonus_repeated_after_mutation_keeps_fixed_budget` (`daily_bonus(20)` →
   `set_active(false)` → снова `daily_bonus(20)` → `attendance_budget() == 7.5`,
   сумма за сутки ≤ 20) и `add_quality_capacity_after_daily_bonus_stay_under_max`
   (`add_venue`/`set_quality`/`set_capacity` между `daily_bonus` и
   `attendance_for_day` не пробивают `max_mood_bonus`); в O(1)-тесте
   `daily_bonus` добавить смысловую проверку стабильности результата без
   второго перф-бюджета.

## evidence

- `tasks/evidence/M47-CULTURE-FOLLOWUP.worktree.build.log` — build
  `sim_culture sim_culture_tests`, `rc: 0` (`ninja: no work to do`).
- `tasks/evidence/M47-CULTURE-FOLLOWUP.worktree.test.log` — `ctest -R culture`,
  `rc: 0`, `1/1 Test #54: culture ... Passed 0.03 sec`.
- `tasks/evidence/M47-CULTURE-FOLLOWUP.worktree.bench.log` — фильтр
  `*all 1000 venues x 1000 days*`, `rc: 0`, `4.5720 ms` (best of 5, budget
  8.0 ms), `1013 assertions in 1 test case`.
- `src/sim/culture/culture.hpp:17-60,211-258,318-327` — контракт регистрирующего
  `daily_bonus`, формула бюджета `max_mood_bonus − зафиксированный
  daily_bonus(pop).mood_delta`, порядок вызова, `booked_daily_mood_`/валидность.
- `src/sim/culture/culture.cpp:132-138,289-427,491-508` — `set_tuning` не
  клампит `used` вниз, `daily_bonus` регистрирует максимум окна, `ensure_day`
  фиксирует mood и сбрасывает `used`, `attendance_for_day`/`grant_attendance`,
  `clear()` сбрасывает новые поля.
- `tests/sim/culture/test_culture.cpp:280-326,677-786,788-824,876-960` — O(1)
  отдельно без бюджета, тесты мутаций `set_active`/`remove_venue`/`set_tuning`,
  `set_tuning` вниз→вверх, сценарий 13.4+6.6=20, единственный перф-бюджет
  best-of-5 8.0/30.0 мс.
- `src/main.cpp:1914-1916,4920-4924,4994-4996` — существующие вызовы
  `daily_bonus`: совместимы с не-`const`; комментарий `:4920` устарел.
- `docs/design/DECISIONS.md:42-50,171-179` — D-002 (единый бюджет, порядок
  вызова, follow-up интеграции) и D-014 (посещаемость 6.6 при 3 местах,
  масштабирование по населению отклонено в M47).
- `tasks/M47/main_trade.yaml:1-21` — интеграция visitors→attendance→mood и
  `sc_culture_*` живёт в `M47-MAIN-TRADE` (зона `src/main.cpp`).
