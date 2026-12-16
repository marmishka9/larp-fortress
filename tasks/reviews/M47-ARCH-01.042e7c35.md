# Critic report — `M47-ARCH-01`

- task: `M47-ARCH-01` «Архитектура: заморозка Wound/close_wound, владения temperature_dk и синтетического id жертвы»
- commit: `042e7c35` (HEAD; два коммита задачи: `ea27365` — ADR/CONTRACTS/комментарии, `042e7c35` — `contracts`-цель в `checks` и evidence)
- zone: `include/contracts/**`, `docs/CONTRACTS.md`, `docs/adr/**`
- date: `2026-12-16`
- critic: `critic`

Ограничение входа: в этой сессии `shell` запрещён (`git diff --stat`/`git show`
недоступны). Изменения сверены по содержимому файлов и `.git/logs/HEAD:373-374`
(оба коммита `M47-ARCH-01` — HEAD); зона — по перечисленным файлам и
отсутствию правок в `include/contracts/combat.hpp`/схемах. Сборку и тесты
заново не перезапускал — взял из evidence: build rc 0 (свежая сборка 44 целей,
линковка `neon_tests`), test rc 0 (5/5 passed: `contracts` 0.43 s,
`entities_body` 14.31 s, `medical` 0.02 s, `medical_perf` 0.40 s, `justice`
0.04 s).

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | `Wound` остаётся 36 байт (`static_assert` не сломан), `WoundOrigin`/`BodyState::scars` принадлежат body, а `close_wound(BodyState&, wound_index)` зафиксирован как модульный API body (не ломает raw-чтение ранений v2–v13) | выполнено | `include/contracts/entities.hpp:123-148`: только комментарий FROZEN + `static_assert(std::is_trivially_copyable_v<Wound>)` и `static_assert(sizeof(Wound) == 36)`; поля/порядок `Wound` не изменены. `docs/adr/0017-m47-health-scars-justice-contract-freeze.md:27-60` и `docs/CONTRACTS.md:816-846` фиксируют `WoundOrigin`/`BodyState::scars`/`BodyState::wound_origins` как типы `src/entities/body/**` (`src/entities/body/health_system.hpp:141-172` — реально там) и `nd::body::close_wound(BodyState&, std::size_t)` как модульный API (не контракт), с `false`-no-op и компактизацией origins. `contracts`-цель пересобрана (evidence build, строки 46-47) и зелёная. Оговорки про формулировки — code major 2/3 и minor 1. |
| 2 | Владение `Health::temperature_dk`: medical меняет только лихорадочный диапазон `[3101, 3120]` dK; внешний перегрев >3120 и значения ниже нормы medical не трогает (D-004/D-015) | частично | Заморозка записана точно по D-004/D-015/D-022 и согласована с кодом в опорных точках: `entities.hpp:168-178` (только комментарий, поле/дефолт `kBodyTemperatureDk = 3101` не тронуты), ADR `:62-80`, CONTRACTS `:847-860` (`[3101,3120]`, `1 dK/тик` при 20 Гц, спад 19 тиков); фактический `medical_healing.cpp:100-122` действительно не трогает >3120 (`external_overheat`), тест `test_medical.cpp:722-738` (3500 и 3500+infection 0.6 остаются 3500) и `:755-774` (спад 3120→3101 за 19 тиков) зелёные. Но абсолютное утверждение «ниже 3101 medical читает, но не изменяет» **противоречит** текущему коду: при `temperature_dk = 3000` и `infection > fever_infection_threshold` (0.25) `target` считается как лихорадочный >3101, и шаг `:110-115` греет 3000→3001→… (вне полосы `[3101,3120]`). Тест `:717-720` проверяет холод только без инфекции. Это pre-existing баг medical-зоны (вне зоны ARCH), но M47-MED-01 обязан его закрыть/покрыть — см. code major 1 / action 2. |
| 3 | Синтетический `kColonyStockVictimId = 0x62000000` и политика sidecar по D-017 (текущая версия + 1 на старте, новые блоки в конец, строгий reject) согласованы; BODY/MED/MAIN могут стартовать без дополнительных правок контрактов | выполнено | ADR `:82-123` и CONTRACTS `:861-871,1186-1204` воспроизводят D-016/D-017. Сверено с кодом: `src/main.cpp` не использует `0x62000000`; занятые диапазоны совпадают — волки `0x40000000+` (`:4351,4775`), рейдеры `0x50000000+` (`:3011,4783`), внешний обвиняемый/жертва `kExternalAccusedIdBase = 0x60000000`/`kExternalVictimIdBase = 0x61000000` (`:510-511`), звери `0x70000000+` (`:561`); текущая версия sidecar `kDemoStateVersionAnimalCare = 13` (`:490`) — ADR честно пишет «на HEAD `469be58` v13», первая M47-задача получает v14; `tasks/M47/main_health.yaml` не фиксирует номер заранее («очередной версии sidecar по D-017»). Задач M47-BODY-01/MED-01/Main-health на месте: `body_origins.yaml`, `med_queue.yaml`, `main_health.yaml`. |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | Заморозка корректна и не ломает ABI: `entities.hpp` — только комментарии, `sizeof(Wound) == 36` и trivially copyable на месте; ADR/CONTRACTS совпадают с D-004/D-015/D-016/D-017/D-022 и с фактическими диапазонами id/версией sidecar v13. Минус: три недозакреплённые детали — (1) правило «ниже 3101 medical не трогает» опровергается текущим `medical_healing.cpp` при инфекции > порога; (2) не сказано, наследует ли `heal` новый предикат `size <= closed_wound_size_m` от `close_wound`; (3) не зафиксирован postcondition сдвига индексов после удаления раны. |
| tests | 4 | Evidence зелёный и свежий: build rc 0 реально компилирует 44 цели (в т.ч. `test_contracts.cpp`, линковка `neon_tests`), test rc 0 — 5/5 passed (`contracts`, `entities_body`, `medical`, `medical_perf`, `justice`); `sizeof(Wound)`/trivially copyable защищены `static_assert` в самом заголовке. Минусы: нет теста на границу «холод + инфекция» (3000 + infection 0.5), evidence назван `.worktree`, а не по sha, и build-команда без `bash scripts/configure-task.sh M47-ARCH-01` из `checks.build`. |
| zone | 5 | Правки только в `include/contracts/entities.hpp` (комментарии), `docs/CONTRACTS.md` (§6.1/§13.1), `docs/adr/0017-*.md`; новый ADR — следующий свободный номер (0016 занят `lua`), дублей нет; `combat.hpp` и схемы не тронуты. `tasks/M47/health_arch.yaml`/evidence — зона оркестратора/исполнителя проверки, не архитектора. Проверка без `git diff` (shell запрещён) — по файлам и `.git/logs/HEAD`. |
| need | 5 | Задача закрывает ровно открытые вопросы §9, которые блокировали старт `M47-BODY-01`/`M47-MED-01`/`M47-MAIN-HEALTH`: без фиксации `Wound` 36 байт и владельца снимка любой кодер мог добавить поля в save-формат; без фиксации `temperature_dk` медицинский тик стёр бы будущий внешний перегрев; без резерва `0x62000000` и политики D-017 три параллельные задачи перезаписали бы один sidecar-блок/номер версии. |
| loop/balance | 4 | Механик и чисел не меняет: зафиксированы `[3101,3120]`, шаг `1 dK/тик` (D-022), неприкосновенность >3120, `kScarMaxPenalty`-контекст через D-015 и D-016-числа без правок. Защищает петлю «рейд → раны → очередь/шрамы → труд/суд» от неявных расхождений между BODY/MED/MAIN и сохраняет совместимость сейвов v2–v13. Прямого изменения фан-цикла нет — оценка 4, не 5. |
| ux/clarity | 4 | ADR-0017 чётко структурирован (контекст/решение/альтернативы/последствия/зоны/риски), §6.1 и §13.1 в CONTRACTS дают кодеру короткую выжимку с правилом изменения. Минус: настоящее время «объявляется в `health_system.hpp`», хотя `close_wound` в заголовке ещё нет (это будущая реализация M47-BODY-01), «остаётся совместимой обёрткой» без предиката `heal`, и противоречие про «ниже 3101» с текущим medical. |

## code

```text
[blocker] —

[major] docs/adr/0017-m47-health-scars-justice-contract-freeze.md:73-77 и
    docs/CONTRACTS.md:857-859 vs src/entities/medical/medical_healing.cpp:86-122 —
    заморожено «значения ниже 3101 dK medical читает, но не изменяет», но
    текущий код при infection > fever_infection_threshold (0.25) считает
    target лихорадочным (>3101) и греет 3000 → 3001 → … даже вне полосы
    [3101,3120] (external_overheat проверяет только > ceiling). Сценарий:
    переохлаждённый житель 3000 dK получает инфицированную рану — медтик
    каждые 1/20 с поднимает его к 3120, перетирая будущую термальную систему,
    ровно то, что запрещают D-004/D-015. Существующий тест
    tests/entities/medical/test_medical.cpp:717-720 проверяет холод только без
    инфекции, в acceptance M47-MED-01 (§7 Medical / med_queue.yaml) этого
    случая нет. Код вне зоны ARCH, поэтому это не блокер заморозки, но
    контракт обязан быть либо приведён к коду (если нагрев холодного больного
    задуман — новая запись D-0NN и правка текста), либо код в M47-MED-01
    должен получить guard «не шагать, если текущее значение < 3101» +
    тест «3000 + infection 0.5 → 3000 после N тиков». Без этого пункт
    acceptance #2 остаётся декларацией.

[major] docs/adr/0017-m47-health-scars-justice-contract-freeze.md:42-55 и
    docs/CONTRACTS.md:831-846 — неоднозначность предиката `heal` vs
    `close_wound`: `close_wound` требует `size <= closed_wound_size_m` (1e-5 м),
    а текущий `HealthSystem::heal` закрывает раны по `!severed &&
    bleeding <= min_bleeding && infection < heal_max_infection` без проверки
    size (src/entities/body/health_system.cpp:549-550). Фраза «heal(BodyState&)
    остаётся совместимой обёрткой для тестов» не говорит, наследует ли heal
    новый size-предикат. Сценарий поломки через один шаг: M47-BODY-01 делает
    heal обёрткой над close_wound — и десятки вызовов
    tests/entities/body/test_scars.cpp:162,192,216,238,301,317,348,... (раны с
    size 0.01–0.04 м, ожидающие `closed == 1` и шрам) краснеют, потому что
    size > 1e-5; либо BODY оставляет старый предикат, и тогда «обёртка» —
    не обёртка, а второй batch-API с другим условием. Заморозить явно одно:
    «heal — batch-API со старым предикатом (без size), close_wound добавляет
    size-условие» ИЛИ «heal делегирует close_wound и наследует size-условие,
    старые тесты обновляются» (второе меняет поведение существующих вызовов
    и должно быть названо в risks).

[major] docs/adr/0017-...:40-57 и docs/CONTRACTS.md:831-846 — не зафиксирован
    postcondition `close_wound` по индексам: API принимает позиционный
    `std::size_t wound_index`, а закрытие раны удаляет её из `health.wounds`
    (текущий `heal_impl` делает in-place компактизацию и `resize(keep)`,
    health_system.cpp:530-587), т.е. на `true` все индексы > wound_index
    сдвигаются на −1. В risks (1) ADR сказано только про внешние мутации
    вектора между вызовом и закрытием. Сценарий: M47-MAIN-01 пишет
    `for (i = 0; i < wounds.size(); ++i) if (close_wound(state, i)) ...` —
    после закрытия первой раны следующая перескакивается и остаётся открытой
    (кровотечение/инфекция/`deferred` висят, хотя медицинский тик их довёл);
    при массовом ранении житель теряет/не получает лечение. Альтернатива:
    в ADR §1 добавить «при `true` рана удалена, индексы > wound_index
    сдвигаются на −1; вызывающий после `true` не инкрементирует индекс
    (или обходит с конца, или собирает индексы заново)» — либо заморозить
    ключ (created_tick+part+type+severed), но это меняет уже принятую
    сигнатуру из D-015/спеки и потребует нового решения; достаточно
    postcondition.

[minor] docs/adr/0017-...:40-42,62 и docs/CONTRACTS.md:831-833 —
    «объявляется в src/entities/body/health_system.hpp» стоит в настоящем
    времени, хотя `close_wound` в заголовке ещё нет (grep по src/** пуст;
    там есть только `WoundOrigin`/`BodyState`/`heal`). Это задача
    M47-BODY-01. Переписать «будет объявлена в M47-BODY-01 (сейчас в
    health_system.hpp отсутствует)» и явно назвать свободную функцию
    `nd::body::close_wound(BodyState&, std::size_t) -> bool` (а не метод
    `HealthSystem::close_wound`): в `tasks/M47/body_origins.yaml` acceptance
    пишет просто `close_wound(BodyState&, wound_index)`, кодер может сделать
    метод, и `main.cpp` не соберётся с вызовом из ADR.

[minor] tasks/evidence/M47-ARCH-01.worktree.build.log — команда без
    `bash scripts/configure-task.sh M47-ARCH-01` из checks.build, имя файла
    `.worktree.` вместо sha. Freshness сомнений не вызывает (44 цели
    пересобраны, `test_contracts.cpp.o` и линковка `neon_tests` в хвосте),
    test rc 0 5/5. Для строгого DoD evidence переснять/переименовать под
    `M47-ARCH-01.042e7c35.{build,test}.log` с точной командой; не блокер.
    Опционально: в tests/integration/test_contracts.cpp нет static_assert на
    `Wound` (36/trivially copyable) — он живёт только в заголовке; для
    симметрии с Tile/ItemStack можно добавить.

зона: ok — include/contracts/entities.hpp (только комментарии),
      docs/CONTRACTS.md (§6.1, §13.1), docs/adr/0017-*.md; combat.hpp и
      схемы не тронуты; tasks/M47/health_arch.yaml и tasks/evidence/** —
      оркестратор/evidence, не зона архитектора. Оговорка: shell запрещён,
      git diff --stat недоступен; сверял по файлам и .git/logs/HEAD:373-374.
тесты: ok по evidence (build rc 0 свежий, test rc 0 5/5: contracts/body/
      medical/medical_perf/justice); не хватает: теста «temperature_dk=3000 +
      infection 0.5 → 3000» (major #1), контрактного static_assert на Wound в
      test_contracts.cpp; evidence назван worktree и без configure-task.
риски: (1) текущий medical при инфекции греет температуру ниже 3101 — если не
      закрыть в M47-MED-01, термальная система позже получит конфликт владения;
      (2) неоднозначность heal/close_wound по size может сломать существующие
      тесты шрамов или тихо изменить поведение heal; (3) позиционный
      close_wound с удалением раны: наивный цикл по i пропустит соседнюю рану;
      (4) «объявляется» в настоящем времени + свободная vs member функция:
      M47-BODY-01 может заморозить другой интерфейс, чем ожидает main.
```

## design

```text
[major] docs/adr/0017-...:73-77 / docs/CONTRACTS.md:857-859 — замороженное
    правило «медицина не трогает значения ниже 3101» — это не только
    техдолг, а защита будущего игрового контрплея: огонь/среда/переохлаждение
    должны оставаться отдельным владельцем `temperature_dk`, иначе медтик
    20 Гц тихо гасит/перегревает состояние среды и обесценивает термальные
    решения игрока (D-004: «medical не сбрасывает внешний перегрев»). В игре
    это уже происходит в углу «переохлаждённый + инфицированная рана»: тик
    warming'а включает не только 3120-потолок, но и подъём с 3000.
    Альтернатива: в M47-MED-01 не шагать вверх при current < 3101 (или
    явно ограничить запись полосой [3101,3120]) + тест; если нагрев холодного
    больного — осознанное упрощение, зафиксировать D-0NN и переписать ADR,
    чтобы дизайнеры не считали внешний холод отдельным владельцем.

[minor] docs/adr/0017-...:40-57 — позиционный API `close_wound` в руках
    интегратора (`main.cpp`: обычно последовательный обход ран) создаёт
    тривиальный для реализации баг «пропуск соседней раны после удаления».
    Для игрока это выглядит как «житель с созревшей раной не перевязан/не
    закрыт, хотя очередь и медик отработали» — лишний тик/риск инфекции,
    который трудно объяснить. Альтернатива: не менять уже принятую сигнатуру
    D-015, а закрепить postcondition сдвига индексов в ADR и acceptance
    M47-MAIN-01 (обход с конца / без ++i на true / сбор индексов до прохода).

нужность: высокая — до заморозки BODY/MED/MAIN шли бы вслепую: `Wound` — вход
    save v2–v13, `temperature_dk` — будущий конфликт с термальной системой,
    синтетические id — коллизии участников суда, а три задачи M47 независимо
    поднимали бы sidecar до v14 (D-017). Задача закрывает §9 и снимает
    межзонные блокеры, не добавляя механики.
игровой цикл: механик не добавляет; защищает шаги «защити → вылечи» (раны/
    шрамы/очередь), «люди/правосудие» (кражи с жертвой-складом 0x62000000) и
    «производство» (труд при шрамах) от будущих расхождений контрактов и
    формата сейва; сам цикл не дублирует.
баланс: чисел не меняет; фиксирует, что лихорадка не становится скрытым
    нормализатором (>3120 не трогается, шаг явный 1 dK/тик по D-022) и что
    sidecar-версии не смешиваются между задачами. Числа краж/шрамов оставлены
    D-016/D-015/D-003 без правок.
фан: руками игрок по-прежнему принимает решения в своих рычагах (рейд/стена/
    лекарства/грядки); задача кода не меняет, но убирает будущую
    необъяснимость «почему холод/перегрев исчез» и «почему рана не закрылась».
упростить: заморозка уже минимальна — один ADR + два раздела CONTRACTS +
    комментарии в entities.hpp; ничего срезать не нужно, и расширять её
    реализацией close_wound/temperature-фикса в этой задаче не следует.
выбросить: простое дублирование семантики в ADR §1/§6.1 и CONTRACTS §6.1
    (оставить один источник + ссылку) — необязательно; реализацию
    close_wound, кап шрамов, очередь и фикс cold+infection — в M47-BODY-01/
    M47-MED-01/M47-MAIN-HEALTH, не в ARCH.
```

## verdict

`approve`

Блокеров в `code`/`design` нет, правок вне зоны нет, заморозка `Wound`/
`close_wound`/`temperature_dk`/`0x62000000`/D-017 соответствует D-004/D-015/
D-016/D-017/D-022 и не ломает ABI. Три `major` — уточнения ADR/CONTRACTS
(heal vs close_wound, postcondition индексов, расхождение cold+infection с
текущим medical) и закрываются до/внутри `M47-BODY-01` и `M47-MED-01`
(actions 1–2); оркестратор обязан внести их до старта этих задач и
зафиксировать в их acceptance. Acceptance #2 частично именно из-за
pre-existing кода medical вне зоны ARCH (major #1), а не из-за дефекта
заморозки.

## actions

1. Архитектор (малая правка ADR-0017 §1/CONTRACTS §6.1 до старта
   `M47-BODY-01`, та же зона): (а) заменить «объявляется» на «будет
   объявлена в `M47-BODY-01`; сейчас в `health_system.hpp` нет» и явно
   назвать свободную `nd::body::close_wound(BodyState&, std::size_t) -> bool`;
   (б) зафиксировать postcondition: на `true` рана удаляется, индексы >
   `wound_index` сдвигаются на −1, вызывающий не делает `++i` после `true`;
   (в) снять неоднозначность `heal`: либо «batch-API со старым предикатом
   без проверки size», либо «делегирует `close_wound` и наследует
   `size <= closed_wound_size_m`» (тогда назвать обновление старых тестов
   шрамов в risks).
2. Оркестратор: в `M47-MED-01` (`tasks/M47/med_queue.yaml` + §7 Medical)
   добавить acceptance/тест «`temperature_dk = 3000` + `infection = 0.5`
   после N тиков остаётся `3000`» и guard в `medical_healing.cpp` (не
   шагать вверх, если текущее значение < 3101), либо, если нагрев холодного
   больного задуман, — запись D-0NN и правку ADR/CONTRACTS; в
   `tasks/M47/body_origins.yaml` привести acceptance к
   `nd::body::close_wound(BodyState&, std::size_t)` и решению по `heal`
   из action 1.
3. Оркестратор: обновить `tasks/M47/health_arch.yaml` — `critic.report` на
   `tasks/reviews/M47-ARCH-01.042e7c35.md`, вердикт `approve`, `state: done`;
   переснять/переименовать evidence в
   `tasks/evidence/M47-ARCH-01.042e7c35.{build,test}.log` точной командой
   `checks.build`/`checks.test` (с `bash scripts/configure-task.sh
   M47-ARCH-01`), т.к. текущие логи `.worktree` уже свежие и rc 0, но
   названы не по sha.

## evidence

- `tasks/evidence/M47-ARCH-01.worktree.build.log` — rc 0, `cmake --build
  build/tasks/M47-ARCH-01 --target contracts neon_tests entities_body
  entities_body_tests entities_medical entities_medical_tests
  entities_medical_perf sim_justice sim_justice_tests -j 2`; в хвосте
  реальная сборка 44 целей и линковка `neon_tests` (свежая сборка, не
  «no work to do»).
- `tasks/evidence/M47-ARCH-01.worktree.test.log` — rc 0,
  `ctest --test-dir build/tasks/M47-ARCH-01 -R
  'contracts|body|medical|justice' --output-on-failure`: 5/5 passed
  (`contracts` 0.43 s, `entities_body` 14.31 s, `medical` 0.02 s,
  `medical_perf` 0.40 s, `justice` 0.04 s), total 15.24 s.
- Прочитано целиком/точечно: `include/contracts/entities.hpp`,
  `include/contracts/combat.hpp`, `docs/CONTRACTS.md` (§6–§6.1, §13.1,
  §17.3), `docs/adr/0017-m47-health-scars-justice-contract-freeze.md`,
  `docs/design/m47-health-scars-justice.md` (§1–§10), `docs/design/
  DECISIONS.md` (D-003..D-022), `tasks/M47/health_arch.yaml`,
  `tasks/M47/body_origins.yaml`, `tasks/M47/med_queue.yaml`,
  `tasks/M47/main_health.yaml`, `tasks/reviews/_template.md`,
  `src/entities/body/health_system.{hpp,cpp}`, `src/entities/body/
  body_factory.hpp`, `src/entities/medical/medical_system.hpp`,
  `src/entities/medical/medical_healing.cpp`,
  `tests/entities/medical/test_medical.cpp`, `tests/entities/body/
  test_scars.cpp` (вызовы heal), `tests/integration/test_contracts.cpp`,
  `src/main.cpp` (диапазоны id, версия sidecar v13, include body/medical),
  `.git/logs/HEAD` (коммиты `ea27365` и `042e7c35` = HEAD), `.git/HEAD`,
  `.git/refs/heads/main`, `scripts/validate-tasks.sh`.
- `git diff --stat`/`git show`/повторный запуск сборки и тестов недоступны
  (shell запрещён в сессии); evidence использован как есть.
