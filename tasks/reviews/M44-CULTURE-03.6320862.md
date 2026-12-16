# Critic report — `M44-CULTURE-03`

- task: `M44-CULTURE-03`
- commit: `cb22c13..6320862` (дифф 6 файлов, +347/−126; из них 3 — логи в `tasks/evidence/`)
- zone: `src/sim/culture/**`, `tests/sim/culture/**`
- date: `2026-12-16`
- critic: `critic`

Проверка выполнена поверх `6320862` (файлы `src/sim/culture/culture.{hpp,cpp}` и
`tests/sim/culture/test_culture.cpp` в HEAD `8480ed5` совпадают с коммитом).
Сборка/тесты/бенч заново не перезапускались: `tasks/evidence/` содержит
зелёные логи с `rc: 0`, снятые на этом рабочем дереве (`worktree`), а именно
build (target `sim_culture sim_culture_tests`), test (`ctest -R culture` — 1/1
passed, 0.45 s) и bench (`*all 1000 venues x 1000 days*` — 6.3774 ms, best of
5, budget 8.0 ms).

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | сумма attendance_bonus за день не превышает max_mood_bonus (дневной бюджет или охват capacity/pop) | выполнено | День — явный параметр: `attendance_bonus(day,id,visitors)` / `attendance_for_day(day,visitors)` (`culture.cpp:292-399`). При смене `day` `ensure_day` сбрасывает `attendance_used_`, тихого автостарта «дня 0» нет. Бюджет = `max_mood_bonus − daily_bonus(1).mood_delta` (`attendance_budget`, `culture.cpp:305-314`), `attendance_for_day` клампит проход по остатку (`culture.cpp:393-398`). Тесты: «attendance_for_day without begin_day grants once per day» (`test_culture.cpp:613`), «daily_bonus plus attendance stays under max» (`:640`), «max_mood_bonus = 5 bounds attendance…» (`:480`), «…all 1000 venues…» (`:713`). |
| 2 | `set_upkeep(id,value)` и пересчёт `daily_upkeep` | выполнено | `set_upkeep` (`culture.cpp:231-244`) правит кеш `active_upkeep_` дельтой O(1); `clamp_upkeep` (`culture.cpp:33-38`) клампит 0..`kMaxUpkeep`, NaN/Neg→0, +inf→`kMaxUpkeep` (это же в `add_venue`, `:153`). Тесты: «set_upkeep updates the cached daily upkeep» (`:351`) и «set_upkeep inf is clamped» (`:663`, включая `add_venue(inf)` и `std::isfinite(daily_upkeep)`). |
| 3 | перф-тест обходит все 1000 мест, не одно | выполнено | Тест «all 1000 venues x 1000 days stay under budget» (`:713-795`) строит 1000 мест, 1000 раз зовёт `attendance_for_day(day, visitors)` по span из 1000 элементов, best-of-5, бюджет 8 мс Debug / 20 мс `ASAN_ENABLED` (`:719-723`), без `REQUIRE` в горячем цикле; лог bench: 6.3774 ms, rc 0. |
| 4 | старые тесты | выполнено | Старые функциональные тесты (праздники, `art_value`, качество/upkeep, `daily_bonus`, старый перф `daily_bonus`) сохранены, тесты посещаемости переписаны под явный `day` и новый бюджет (`:430-611`); ни один тест не отключён. |
| — | evidence / DoD | выполнено частично | Логи `tasks/evidence/M44-CULTURE-03.worktree.{build,test,bench}.log` с настоящим `rc: 0` и хвостами есть и лежат в коммите. Но `tasks/M44/culture_budget_fix.yaml` всё ещё без `state`, `evidence`, `critic.report`, `critic.verdict: pending`; отдельного `zone`-лога нет (зона подтверждается `git show --stat`). Это зона оркестратора, не блокер кода — см. action 1. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | Явный `day` убран из тихого состояния: `ensure_day` сбрасывает бюджет только при смене дня; бюджет сведён к одному дневному настроению (`max − daily_bonus(1).mood_delta`), `attendance_used()`/`remaining()` больше не противоречат `max` после `set_tuning`; `+inf` upkeep клампится и в `add_venue`, и в `set_upkeep`. Остаётся тонкость: `attendance_budget()` считается от *текущего* набора мест, а не от `daily_bonus`, применённого в начале дня, — при мутации места между применением `daily_bonus` и начислением посещаемости или при `set_tuning` вниз-вверх в один день суммарный mood может превысить `max`. |
| tests | 4 | Три затребованных теста (`attendance_for_day without begin_day…`, `daily_bonus plus attendance…`, `set_upkeep inf is clamped`) есть и проверяют именно исправленные дефекты; добавлены короткий/длинный/пустой span, неактивное место, `max_mood_bonus = 5`, оба клампа `+inf` (set_upkeep и add_venue), best-of-5 + ветка ASAN. Нет теста на мутацию места/`set_tuning` между `daily_bonus` и `attendance_for_day`; в файле остался дублирующий старый перф-тест `1000 venues … under 5 ms` (он меряет O(1) `daily_bonus`, имя вводит в заблуждение). |
| zone | 4 | Код ровно в `src/sim/culture/**` и `tests/sim/culture/**`; `include/contracts/sim.hpp` и схемы не тронуты. В коммит дополнительно попали 3 лога `tasks/evidence/M44-CULTURE-03.worktree.*` — это ожидаемое место evidence (метаданные проверок), но формально вне зоны кодера; task yaml не обновлён (оркестратор). |
| need | 3 | По D-002 (accepted) API оставлен как заготовка под явный день и единый дневной бюджет; `visitors` в `src/` всё ещё никто не производит, вызывающих `attendance_for_day`/`set_upkeep` в игре нет. Ценность на этом этапе — снятие тихого автостарта и двойного лимита до подключения; сам игровой эффект появится только с follow-up-интеграцией. |
| loop/balance | 3 | Формула бюджета теперь защищает от двойного `max` и от складывания 1000 мест, но по-прежнему одно полностью занятое место может выбрать весь остаток дневного бюджета (при пустой культуре — весь `max_mood_bonus`), а второе место даёт 0 mood и только upkeep. D-002 явно отложил масштабирование по населению в follow-up — без него шаг «построй» для культуры остаётся перекошенным. |
| ux/clarity | 4 | Заголовок теперь однозначно описывает явный `day`, формулу бюджета, отсутствие автостарта и кламп upkeep до `kMaxUpkeep`; `Venue::quality_per_capacity` помечен read-only; противоречие `attendance_used()` с `max` устранено. Остаётся одна зависящая от будущего тонкость: `attendance_budget()` молча опирается на инвариант «`daily_bonus` не зависит от `pop > 0`». |

## code

```text
[blocker] нет.

[major] src/sim/culture/culture.cpp:305-314 — `attendance_budget()` вычисляется
          от текущего состояния мест, а не от того `daily_bonus`, который уже
          применён за день. Сценарий поломки: интегратор в начале дня применяет
          `daily_bonus(pop)` (например 10 при одном храме), затем игрок в тот же
          день отключает/сносит храм (`set_active(false)` или `remove_venue`), и
          `attendance_for_day(day, visitors)` видит бюджет `20 − 0 = 20`; сумма
          mood культуры за сутки становится 10 + 20 = 30 > max_mood_bonus.
          Симметрично `set_tuning`: уменьшили `max` (used клампится вниз,
          `culture.cpp:134-138`), потом вернули прежний `max` в тот же день —
          можно выдать ещё раз и превысить потолок. Сейчас вызывающих нет и при
          вызове `daily_bonus` и `attendance_for_day` в одном тике без мутаций
          между ними инвариант держится, поэтому не блокер; но контракт надо
          закрепить: либо считать бюджет от переданного/зафиксированного на день
          `daily_bonus`, либо явно задокументировать «вызывать в одном тике,
          до обработки команд» и покрыть тестом. Сделать в follow-up интеграции
          (action 2), не оставлять неявным.

[minor] src/sim/culture/culture.cpp:305-309 — бюджет считается через
          `daily_bonus(1)`, потому что сейчас `daily_bonus` для любого `pop > 0`
          одинаков. Если в будущем `daily_bonus` станет зависеть от населения
          (что уже обсуждалось в ревью), бюджет и комментарий молча разойдутся.
          Достаточно либо принимать `pop` в `attendance_budget`/`attendance_for_day`
          явно, либо в тесте зафиксировать `daily_bonus(1).mood_delta ==
          daily_bonus(1000).mood_delta` как контрактный инвариант.

[minor] tests/sim/culture/test_culture.cpp:273-315 — старый перф-тест «1000
          venues over 1000 days stay under 5 ms» остался рядом с новым
          `all 1000 venues … under budget` и меряет O(1) `daily_bonus`, а не
          посещаемость; название «under 5 ms» противоречит актуальному бюджету
          из заголовка (8 мс Debug). Не удалять как тест, но переименовать в
          «daily_bonus stays O(1)» или убрать дублирующий бюджет, чтобы не было
          двух разных «5/8 мс» для одной зоны.

[minor] tasks/M44/culture_budget_fix.yaml — нет полей `state`, `evidence`,
          `critic.report`, `critic.verdict: pending`; при закрытии задачи
          `scripts/validate-tasks.sh --strict` потребует их и путь к этому
          отчёту. Правка зоны оркестратора (action 1), не кодера.

зона: ok — код в src/sim/culture/** и tests/sim/culture/**, include/contracts/sim.hpp
      не тронут; 3 новых лога в tasks/evidence/ — метаданные проверок вне кодовой
      зоны, но в штатном месте.
тесты: ok по acceptance; не хватает (1) инварианта «мутация места между
      daily_bonus и attendance_for_day не даёт превысить max», (2) сценария
      set_tuning вниз→вверх в один день, (3) явной фиксации, что daily_bonus
      не зависит от pop > 0 (или параметра pop в бюджете).
риски: через полгода появится интеграция посещаемости в tick_culture с
      мутациями мест/тюнинга между вызовами — и потолок «≤ max за сутки» тихо
      перестанет держаться без какого-либо лога. Второй риск — единый бюджет
      без масштабирования по населению («один храм выбирает весь день»), пока
      D-002 откладывает это в follow-up.
```

## design

```text
[blocker] нет.

[major] Баланс «одно место = весь дневной бюджет» не изменился: при дефолтном
  `max_mood_bonus = 20` и одном храме качества 1.0 (daily mood 10) бюджет
  посещаемости 10, и полностью занятый храм выбирает его целиком; второе место
  получает 0 mood, но требует upkeep. D-002 (accepted) явно отложил
  масштабирование бюджета по населению (`max × clamp(pop/16, 1, 4)`) и
  под-бюджеты по видам в follow-up вместе с данными `pop`, поэтому это не
  блокер текущего API-фикса, но до интеграции игрок увидит перекос «одно-два
  места на колонию». Альтернатива на follow-up: бюджет = `max_mood_bonus −
  daily_bonus(pop).mood_delta`, масштабированный множителем от `pop`, и
  отдельный тест на рост числа мест при большой колонии.

[major] Потребителя всё ещё нет: `attendance_for_day`, `attendance_bonus`,
  `begin_day`, `set_upkeep` не вызываются из `src/` (в `tick_culture` только
  `daily_bonus`/`daily_upkeep`), `visitors` никто не производит. По D-002 это
  осознанно принято как «API с параметром day + обязательный follow-up
  интеграции», так что закрытие задачи допустимо, но без follow-up-задачи
  (`caused_by: M44-CULTURE-03`) механику игрок не увидит вообще. Follow-up
  должен включать «visitors из pop → attendance_for_day(day) → mood» и строку
  «посещаемость сегодня: N/M» в панели I.

нужность: средняя. Тихий автостарт дня и двойной дневной лимит — реальные
  дефекты будущей интеграции, их фикс дешёв; сам span-проход и upkeep-кламп
  полезны, но ценность для игрока появится только после follow-up-интеграции.
игровой цикл: усиливает шаг «построй/содержи» (upkeep уже списывается,
  бюджет не даёт стека бонусов по 1000 мест), но посещаемость пока вне петли:
  нет посетителей, нет обратной связи, `daily_bonus` дублируется как второй
  (теперь ограниченный) источник mood.
баланс: потолок «daily + attendance ≤ max_mood_bonus» теперь корректен и
  покрыт тестами; остаётся перекос «одно полное место выбирает весь остаток
  бюджета» и отсутствие масштабирования по населению — зафиксировано в D-002
  как follow-up.
фан: новых решений в минуту задача не даёт — игрок не видит ни бюджета, ни
  посетителей; появится с моделью посещаемости и UI-строкой. Сейчас это
  инфраструктурный фикс перед механикой.
упростить: 80% ценности за 20% кода — оставить явный `day` и единый бюджет
  `max − daily_bonus`, одно место в горячем цикле не сканировать отдельной
  веткой «пустой span» (уже дёшево); в тестах убрать дублирующий старый
  перф-бюджет `under 5 ms` и держать один «all venues» best-of-5.
выбросить: на этом этапе — ничего критичного; span-проход и upkeep-кламп уже
  в коммите и покрыты тестами, удаление только увеличит будущую работу по
  интеграции.
```

## verdict

`approve`

## actions

Ровно 3 конкретных действия:

1. Закрыть DoD по задаче (зона оркестратора): добавить в
   `tasks/M44/culture_budget_fix.yaml` `state: done` (или `review` до мержа),
   `evidence: [tasks/evidence/M44-CULTURE-03.worktree.build.log,
   tasks/evidence/M44-CULTURE-03.worktree.test.log,
   tasks/evidence/M44-CULTURE-03.worktree.bench.log]`,
   `critic: {required: true, verdict: approve, report:
   "tasks/reviews/M44-CULTURE-03.6320862.md"}`, строку на доску и прогнать
   `bash scripts/validate-tasks.sh --strict tasks/M44/culture_budget_fix.yaml`;
   при закрытии батча — снять ещё `zone`-лог.
2. Открыть follow-up-задачу (`caused_by: [M44-CULTURE-03]`, по D-002):
   «visitors из pop → `attendance_for_day(day, visitors)` → mood + строка
   “посещаемость сегодня: N/M” в панели I»; в её рамках зафиксировать порядок
   вызова `daily_bonus(pop)` → `attendance_for_day(day, …)` в одном тике
   (или считать бюджет от зафиксированного на день `daily_bonus`) и
   масштабировать бюджет по населению, чтобы одно полное место не выбирало
   весь дневной mood колонии.
3. Добить тесты и мелочи в зоне культуры: добавить тест «мутация
   `set_active`/`remove_venue`/`set_tuning` между `daily_bonus(pop)` и
   `attendance_for_day(day, …)` не даёт сумме за день превысить
   `max_mood_bonus`» (после выбранного в action 2 контракта), тест
   «`set_tuning` вниз→вверх в один день не выдаёт бюджет дважды» и
   переименовать/свести дублирующий перф-тест
   `tests/sim/culture/test_culture.cpp:273` `"1000 venues … under 5 ms"` в
   тест O(1) `daily_bonus`, оставив один «all 1000 venues … under budget»
   (best-of-5, 8 мс Debug / 20 мс ASAN).

## evidence

- `tasks/evidence/M44-CULTURE-03.worktree.build.log` — build `sim_culture
  sim_culture_tests`, `rc: 0`, ld-warning о дубле библиотек (не ошибка).
- `tasks/evidence/M44-CULTURE-03.worktree.test.log` — `ctest -R culture`,
  `rc: 0`, `1/1 Test #54: culture ... Passed 0.45 sec`, 100% tests passed.
- `tasks/evidence/M44-CULTURE-03.worktree.bench.log` — `sim_culture_tests
  "*all 1000 venues x 1000 days*"`, `rc: 0`, 6.3774 ms (1000 venues × 1000
  days, best of 5, budget 8.0 ms), 1013 assertions.
- `src/sim/culture/culture.cpp:31-38,132-139,231-244,292-399` — `clamp_upkeep`,
  кламп `attendance_used_` в `set_tuning`, `ensure_day`/`begin_day`,
  `attendance_budget`/`attendance_used`/`attendance_remaining`,
  `attendance_bonus`/`attendance_for_day` с явным `day`.
- `src/sim/culture/culture.hpp:39-53,61-67,127-130,209-249` — доки
  явного дня/единого бюджета, `kMaxUpkeep = 1e6`, read-only
  `quality_per_capacity`, сигнатуры `attendance_bonus(day,id,visitors)` и
  `attendance_for_day(day, visitors)`.
- `tests/sim/culture/test_culture.cpp:430-795` — бюджет/`max=5`/неактивные
  места/явный день без `begin_day`/`daily_bonus + attendance ≤ max`/
  `set_upkeep(+inf)`/все 1000 мест best-of-5 (8 мс Debug, 20 мс ASAN).
- `docs/design/DECISIONS.md:42-50` — D-002: явный `day`, единый бюджет,
  интеграция посетителей и масштабирование по населению — follow-up.
- `git show --stat 6320862` — 6 файлов: `src/sim/culture/culture.{hpp,cpp}`,
  `tests/sim/culture/test_culture.cpp` и 3 evidence-лога;
  `include/contracts/sim.hpp` не изменён; `git diff 6320862 HEAD` по зоне
  пуст.
