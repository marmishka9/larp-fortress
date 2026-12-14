# Critic report — `M43-SCHEDULE-02`

- task: `M43-SCHEDULE-02`
- commit: `99740a96` (дифф — `git show 99740a96`)
- zone: `src/sim/schedule/**`, `tests/sim/schedule/**`
- date: `2026-12-14`
- critic: `critic`

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | `assign_shift(shift)` даёт блоки Sleep/Work/Eat/Leisure без дыр | выполнено | `test_assign.cpp`: `assign_shift fills every activity for each shift` проверяет все 4 активности и `validate()==None` для Day/Evening/Night; `assign_shift day equals the standard day` сверяет с `standard_day()` поминутно; `covered_minutes()==1440`. Отдельно покрыты вырожденные окна 0..24 и 10..12. |
| 2 | `activity_at` учитывает смену/сезон и пересечения часов | выполнено | `activity_at` сезон кросс-проверен двумя путями: `plain.activity_at(m, season)==assign_shift(season).activity_at(m)` и `== from_shift(season)` (последний — уже существующая M5-семантика, т.е. не тавтология). Пересечения: `overlap policy picks priority or later slot` (priority/later/равные/nullptr), `priority overlap works together with the season shift`. |
| 3 | 1000 расписаний <2 мс, старые тесты | выполнено (с оговоркой) | `LastTest.log` (см. evidence): `1000 residents seasonal+priority, best = 0.814 ms`, plain `0.144 ms`, budget 2.0; всё 27 test cases / 27713 assertions passed — старые `test_blocks`/`test_shifts`/`test_perf` на месте. Оговорка: перф мерян на 2-блочных `from_shift`-расписаниях, а не на 5-блочных `assign_shift` (см. code `[major]`). |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | Логика перфа и сезона верна, полночь/пересечения разобраны, `write_hours` корректно склеивает wrap-блок. Минус — нет защиты от вырожденных окон (24 ч работы → 0 ч сна) и расхождение `fill_day`/`activity_at` на «грязной» таблице приоритетов (см. minor). |
| tests | 4 | Сильный набор: без дыр, через полночь, сезон, приоритеты, `fill_day` vs `activity_at`, вырожденные окна. Не хватает: перф на 5-блочных/24-блочных расписаниях, кросс-проверка `fill_day(HigherPriority)` на **пересекающемся** расписании, комбинированная сезонная маска. |
| zone | 5 | `git show --stat` — ровно 5 файлов в двух зонах, контракты/схемы не тронуты. |
| need | 3 | Нужная инфраструктура Этапа 5, но в этом коммите не влияет на жителей: ни AI, ни витрина не используют `assign_shift`/`ActivityQuery`, API не вынесен в `include/contracts/**`. |
| loop/balance | 3 | Усиливает слой «житель живёт по расписанию», но в петлю explore→gather→build→defend пока не входит; ручных решений игрока в коммите нет; окно работы >16 ч молча даёт 0–8 ч сна. |
| ux/clarity | 4 | Комментарии точные, единицы и wrap описаны. Минус — два независимых способа применить сезон и две несовместимые модели смены (`from_shift` vs `assign_shift`) в одном модуле. |

## code

```text
[blocker] нет.

[major] tests/sim/schedule/test_perf.cpp:62,115 — бенч нового пути мерян на
  schedules из `Schedule::from_shift` (2 блока: Work+Sleep), а `assign_shift`
  этого же коммита даёт 5 блоков. `fill_day(HigherPriority)` линейна по числу
  блоков (schedule.cpp:398-415), поэтому 0.814 мс на 2 блоках может вырасти
  ~в 2.5× и подойти к бюджету 2 мс на реальных 5-блочных расписаниях. Сценарий:
  интегратор планирует смены через `assign_shift`, гоняет перф на 1000 жителях —
  может неожиданно вылезти за 2 мс при зелёном коммите. Действие: добавить
  перф-сценарий с `assign_shift(shift_profile(...))` (5 блоков) и worst-case 24
  блока, при провале — предвычислять 24-часового победителя один раз.

[major] process — нет `tasks/evidence/M43-SCHEDULE-02.99740a96.*.log`. Реальные
  результаты взяты из `build/tasks/M43-SCHEDULE-02/Testing/Temporary/LastTest.log`
  (mtime 16:31 совпадает с mtime источников; коммит 16:33), но DoD требует
  формальный evidence. Перезапустить в этой сессии не смог: shell-команды
  сборки/запуска тестов отклоняются средой (permission denied), поэтому не
  привожу свой прогон.

[major] architecture — новый API (`assign_shift`, `ActivityQuery`,
  `OverlapPolicy`) объявлен только в `src/sim/schedule/schedule_types.hpp`.
  По AGENTS.md §2 межмодульные включения идут только через `include/contracts/**`,
  а в `sim.hpp` расписаний нет. Значит, подключить это к жителям/AI сейчас нельзя
  без отдельной contract-задачи архитектора: фича остаётся library-only и на
  поведение жителей не влияет.

[minor] src/sim/schedule/schedule.cpp:397 — `best_priority.fill(kPriorityLowest+1)`
  (6), а `ActivityPriorities::value` — публичный массив. Если кто-то запишет
  туда значение >6 (минуя `set_priority`, который зажимает 1..5), `fill_day`
  сочтёт блок «не покрытым» и оставит Idle, тогда как `activity_at` (found-guard,
  schedule.cpp:308) вернёт активность. Две ветки разойдутся. Починить: fill(255)
  или зажать `priority()`.

[minor] src/sim/schedule/schedule.cpp:113 — размещение сна зависит от
  `profile.shift`, а окно работы — от `work_start/end_hour`. Самодельный профиль
  с ночным окном, но `shift=Day`, получит «дневной» сон. Тест `full_day` это не
  ловит, потому что там всё сутки — работа.

[minor] src/sim/schedule/schedule.cpp:101-120 — нет инварианта «на сон остаётся
  ≥N часов»: профиль с окном 0..24 даёт 0 ч сна и это считается валидным
  (`all_work.validate()==None`). Для будущего баланса — либо клэмп окна, либо
  диагностический флаг.

[minor] tests — `fill_day(out, query)` с `HigherPriority` сверяется с
  `activity_at` только на непресекающемся night-расписании; на явном
  пересечении блоков (`set_block` Work+Sleep, как в `overlap policy`) кросс-
  проверки нет. Также не покрыт `fill_day` в сезонном `LaterSlot`-пути
  (schedule.cpp:381-389) на заполненном расписании.

зона: ok — только `src/sim/schedule/**` и `tests/sim/schedule/**`, `git show --stat`.
тесты: 27 cases / 27713 assertions passed (LastTest.log); старые тесты сохранены,
  ничего не отключено. Пробелы — см. minor/major выше.
риски: 5-блочные перф-расписания могут подойти к бюджету; двойное применение
  сезона (bake-in + per-query) при неаккуратном вызове; дублирование моделей
  `from_shift` (Work+Sleep) и `assign_shift` (5 блоков) — интегратор может взять
  не ту.
```

## design

```text
[major] Фича пока не входит в игру: ни `UtilityAI`, ни витрина не вызывают
  `assign_shift`/`ActivityQuery`, а `include/contracts` их не экспортирует.
  Игрок и жители не меняются — это заготовка. Это нормально для module-level
  задачи, но батч не должен заявлять «расписания влияют на жителей». Нужна
  явная интеграционная задача (contract + подключение к `src/sim/ai`).

[major] Два способа применить сезон: запечь в `assign_shift(target, profile,
  season)` и/или спросить `activity_at(m, season)`. Ничто не мешает применить
  оба (построить сезонное расписание и потом запросить его с тем же сезоном —
  сдвиг удвоится). Плюс две модели смены в одном модуле: `from_shift`
  (Work + сон на всё остальное) и `assign_shift` (реалистичные 5 блоков).
  Это создаёт «правильный/неправильный» выбор у интегратора. Альтернатива:
  оставить один канонический путь сезона (per-query) и один билдер смены.

[minor] Баланс: жёстко зашиты 8 ч сна и 2 часовых приёма пищи, без кнобов.
  Окно работы >16 ч молча съедает сон (валидное расписание с 0 ч сна).
  Если такое попадёт в профиль смены, жители будут без сна без предупреждения.
  Альтернатива: валидатор профиля с минимумом сна.

нужность: средняя — нужная инфраструктура Этапа 5 (гейт «1000 жителей живут»),
  но в этом коммите нет игрового эффекта.
игровой цикл: усиливает слой потребностей/поведения («житель спит/работает/
  ест/отдыхает»); в explore→gather→build→defend не входит и ничего там не
  дублирует. Дублирует существующий `nd::sim/ai::Schedule` — тот пока
  единственный, кто реально рулит жителями.
баланс: пока нейтрален; опасность — вырожденные окна без сна и отсутствие
  кнобов (длина сна/еды, сезонный сдвиг) для будущего тюнинга.
фан: в коммите нет решений игрока — только данные. Решения появятся, когда
  будет назначение смен в ростере/UI; тогда «кому какую смену» станет
  осмысленным выбором (ночные работники vs дневные).
упростить: один путь сезона; общий билдер смены вместо `from_shift` +
  `assign_shift`.
выбросить/отложить: `assign_shift(target, profile, SeasonMask)` bake-in
  перегрузку (сезон уже покрыт `ActivityQuery::season`) — до появления
  интегратора, который выберет канонический путь.
```

## verdict

`approve`

Замечания `[major]` закрываются оркестратором отдельными действиями (evidence,
перф на реальных расписаниях, contract/интеграция), в коде и дизайне блокеров
нет.

## actions

1. Добавить перф-сценарий на **реальных** расписаниях: 1000 × `assign_shift(shift_profile(...))` (5 блоков) и отдельный worst-case на 24 блока; если `best_ms >= 2` — предвычислять 24-часового победителя по приоритетам один раз на расписание.
2. Положить формальный evidence `tasks/evidence/M43-SCHEDULE-02.99740a96.{build,test,bench}.log` с `rc` (текущий `LastTest.log` подтверждает 27 cases / 0.814 мс, но не является evidence по DoD); перезапуск команд из `checks`.
3. Решить один канонический путь сезона (оставить `ActivityQuery::season`, убрать `assign_shift(..., SeasonMask)` или наоборот) и завести contract-задачу на экспорт `assign_shift`/`ActivityQuery` в `include/contracts/**` с подключением к `src/sim/ai`, чтобы фича реально влияла на жителей.

## evidence

- `build/tasks/M43-SCHEDULE-02/Testing/Temporary/LastTest.log` — единственный доступный лог: `27 test cases`, `27713 assertions`, `All tests passed`; перф `0.144 мс` (plain) и `0.814 мс` (seasonal+priority), budget 2.0 мс. mtime бинарника/источников 16:31 совпадает, коммит 16:33 — лог соответствует коду.
- `tasks/evidence/M43-SCHEDULE-02.99740a96.*.log` — **отсутствует** (см. `[major] process`).
- `git show --stat 99740a96` — 5 файлов, все внутри зоны.
- Свой прогон не делал: shell-команды сборки/запуска тестов отклонены средой (permission denied).
