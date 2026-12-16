# Critic report — `M47-FIRE-01`

- task: `M47-FIRE-01`
- commit: `8029949..f7ddea6` (HEAD `f7ddea6`, «M47-FIRE-01: cooldown/hot tiles, O(1) damp/fuel bitsets, Release bench»)
- zone: `["src/world/fire/**", "tests/world/fire/**"]`
- date: `2026-12-16`
- critic: `critic`

Изменения только в зоне задачи + evidence: `src/world/fire/{fire_system.hpp,fire_system.cpp}`, `tests/world/fire/{CMakeLists.txt,test_fire.cpp,test_fire_cooling.cpp,test_fire_suppression.cpp}`, `tasks/evidence/M47-FIRE-01.worktree.{build,test,bench,release}.log`. Контракты (`include/contracts/world.hpp`), схемы и `src/save/**` не тронуты — `git diff --stat 8029949..f7ddea6 -- include/contracts data/schema src/save` пуст. Сборку/тесты/бенч заново не запускал: взял из evidence (4 лога rc 0; в хвосте release/bench фигурирует новое имя теста `10k filled damp+hot+fuel` и 31 test case / 67199 assertions, т.е. логи сняты уже с этим диффом, а не до правок). Сверил дифф с `docs/design/m47-fire-showcase.md` (§4.2, §7.1, §10.2), D-010/D-011/D-005/D-017/D-023, `docs/PERFORMANCE.md` §2 («Огонь и дым 1,0 мс / 10k»), `World`/`TileGrid` (`src/world/world.cpp`, `src/world/tile/tile_grid.{hpp,cpp}`) и `src/main.cpp` (`world_ = std::move(generated)`).

## acceptance_checked

| # | Критерий | Статус | Комментарий |
|---|---|---|---|
| 1 | §7.1: Остывание: `FireOptions::cooldown_dk_per_s` (default 0) и `max_hot_tiles` (16384); при cooldown 100 dk/s тайл после BurnedOut/Extinguished и прогретые соседи возвращаются к `kRoomTemperatureDk` не позже 60 шагов 1 Гц после последнего события; при `cooldown_dk_per_s = 0` все тесты M9/M46 проходят без изменения ожиданий | выполнено | Дефолты: `fire_system.hpp:226-229` (`0.0f`, `kFireMaxHotTiles = 16384`), проверены `test_fire_cooling.cpp:65-66`. Остывание: `cool_hot` (`fire_system.cpp:485-532`) — `drop = cooldown * dt`, кламп в `kRoomTemperatureDk` и удаление из списка; Burning-ячейка пропускается (`index_[slot] != 0`), `kInvalidTemperatureDk`/`<= room` удаляются без записи. Тесты: burned-out + прогретый сосед ≤60 шагов (`test_fire_cooling.cpp:58-107`, в т.ч. `hot_tiles()==0`), extinguished ≤60 шагов (`:109-143`), cooldown 0 — тайл остаётся горячим (`:145-169`). Арифметика витрины: wood peak = 2932 + 4800 = 7732 dk (600 dk/s × ∫intensity по 40/5 ед. = 4800), 4800/100 = 48 шагов ≤ 60 — критерий откалиброван под showcase-wood, для более горячих props 60 шагов не гарантируется (см. риски). `test_fire_wind.cpp` не менялся; в `test_fire.cpp` ожидания сохранены, добавлены только настройка cooldown/hot и новые REQUIRE. Evidence: `world_fire` Passed 2.83 s, 31 test case, 67199 assertions. |
| 2 | §7.1: `hot_tiles() <= max_hot_tiles`; при переполнении список не растёт; `active_tiles()` и `hot_tiles()` не учитывают мёртвые ячейки после `douse()` вне шага; доступ к `damp_`/`hot_`/`tile_fuel_` в горячем пути O(1) без бинарного поиска в цикле соседей | выполнено (с оговоркой) | Лимит: `add_hot` (`fire_system.cpp:438`) отсекает `hot_.size() >= max_hot_tiles`; тест `test_fire_cooling.cpp:171-211` (max 3, 5 douse → 3, затем 25 тиков → 0). `douse()` вне шага: `extinguish` + `remove_cell` (`:583-588`), `active_tiles()==0`, `hot_tiles()` не вырос; но проверка «мёртвая ячейка не в hot_» замаскирована полным списком (лишний 4-й тайл отсекается капом) — см. minor по тестам. O(1): биты `damp_bits_`/`tile_fuel_zero_bits_` (`:297-301, 361-364`) + SlotMap для `damp_`/`hot_`/`tile_fuel_`, `binary_search`/`lower_bound`/`sort` в `src/world/fire/**` отсутствуют (grep пуст); в цикле соседей проверки damp/zero-fuel — бит, без hash-поиска (`:870-875`). Оговорки: `sync_hot` кладёт горящий тайл в `hot_` при частичном `douse()`; уменьшение `max_hot_tiles` на лету инвариант не пересобирает (см. minor). |
| 3 | §7.1: Пустой шаг (0 ячеек, 0 мокрости, 0 рассеиваемого дыма) не выделяет `index_` (память FireSystem не растёт до первого ignite/douse), `ticks()` при этом растёт как раньше | выполнено | `step_once` (`fire_system.cpp:710-714`): ранний выход до `ensure_grid()` при пустых `cells_/damp_/hot_/tile_fuel_/fading_smoke_`, `++ticks_`. `ensure_grid` аллоцирует `index_` (+ битсеты 1 бит/тайл и dirty-чанки) только при первом `ignite()`/`douse()`/`set_tile_fuel()`/непустом шаге. Тест `test_fire_cooling.cpp:240-265`: два пустых `tick()` → `ticks()==2`, счётчики 0; затем `ignite()` после пустых шагов работает, `ticks()==3`. Оговорка: тест не наблюдает саму аллокацию `index_` (нет аксессора/хука памяти) — проверено по коду; `set_tile_fuel()` по-прежнему зовёт `ensure_grid` (как в baseline). |
| 4 | §7.1: Бенч world_fire: 10k горящих + 16 384 мокрых (`damp_`) + 16 384 горячих (`hot_`) + 16 384 переопределений топлива (`tile_fuel_`) — p95 ≤ 1.0 мс в Release и ≤ 10 мс в Debug; лог бенча в `tasks/evidence/` | выполнено | `test_fire.cpp:284-376`: 16384 `set_tile_fuel(...,50)`, 16384 тайла предварительно раскалены до 60000 dk и политы `douse(2.0)` (остаются > room все 30 шагов → `hot_` полон), 10k горящих на z=1; после прогона проверяется целостность `active_tiles()==10000`, `damp_tiles()==16384`, `hot_tiles()==16384`, `tile_fuel_overrides()==16384`. Evidence: `worktree.bench.log` (Debug) — p95 4.814 / 4.764 / 5.058 мс при бюджете 10.0; `worktree.release.log` (Release) — avg 0.524/0.578/0.558, p95 **0.591 / 0.635 / 0.595** мс при бюджете 1.0/1.0 (третий сценарий wind+smoke — 5.0 мс по существующему порогу). Оба лога rc 0, 31 test case. Риск шума на Release-пороге — minor/риски ниже. |
| 5 | §7.1: Очередь событий: 10k горящих тайлов, 600 шагов, `burn_hazard_repeat_ticks = 4` — `dropped_events() == 0`, счётчики Ignited == BurnedOut == Collapsed == 10000; регрессия `douse_then_ignite_same_tile`: после `douse()` тайл можно снова поджечь без `tick()` до конца шага, без force мокрый тайл не зажигается | выполнено | Новый тест `test_fire_suppression.cpp:491-524`: 10k `ignite`, `repeat_ticks=4`, короткое топливо (fuel 4, rate 1), 600 `tick()`, `dropped_events()==0`, `Ignited/BurnedOut/Collapsed == 10000`, `active_tiles()==0`. Тест жёстче main (не вызывает `clear_events()` между шагами) и всё равно без вытеснения — очередь держит. Регрессия `douse_then_ignite_same_tile` — существующий тест `test_fire_suppression.cpp:199`, в диффе не изменён, проходит в 31/31 (новый `sync_hot` после `douse()` его не ломает). |

## scorecard

| Блок | Оценка | Почему |
|---|---|---|
| correctness | 4 | Остывание, лимит `hot_`, ранний выход пустого шага, O(1)-битсеты и SlotMap/hot-чанки реализованы корректно по acceptance; переупорядочивание проверок соседей (damp/zero-fuel до `entry_for`) семантически эквивалентно (все ветки — `continue`), инвариант «`damp_` только с water > 0» соблюдён. Минусы: сырой `Tile*` в `HotEntry` (lifetime/подмена `World`), `sync_hot` добавляет горящий тайл при частичном `douse()`, инвариант `hot_tiles() <= max_hot_tiles` не держится при уменьшении кноба на лету, `hot_` наполняется и тратит ~0,8 МБ даже при `cooldown_dk_per_s = 0`. |
| tests | 4 | Покрыты все 5 пунктов acceptance: дефолты/остывание/≤60 шагов/cooldown 0, лимит+переполнение+0 выключает остывание, пустой шаг+первый ignite, бенч 10k+16k×3 в Debug и Release, очередь 10k×600 с repeat=4, существующая регрессия douse→ignite. Тесты не отключались, старые ожидания не ослаблялись (в `test_fire.cpp` только добавлены настройка/проверки). Пробелы: dead-cell проверка замаскирована полным списком; пустой шаг не доказывает отсутствие аллокации `index_`; нет тестов на частичный `douse()` по горящему, подмену/пересоздание `World` того же размера, уменьшение `max_hot_tiles` на лету, сброс битсетов `tile_fuel` 0→>0 и `damp` после испарения, `kInvalidTemperatureDk` в `hot_`. |
| zone | 5 | Только `src/world/fire/**`, `tests/world/fire/**` и конвенционные `tasks/evidence/*.log`; `include/contracts/world.hpp`, `data/schema/**`, `src/save/**` не тронуты; `tasks/M47/fire_cooling.yaml` не правился. |
| need | 5 | Без этой задачи FIRE-02 оставлял бы тайлы горячими навсегда (спека §4.2: «0 — тайл остаётся горячим навсегда (баг витрины)»), `sc_fire_hot` §5.4 нечем было бы считать, а 16k damp/hot/fuel ломали бы бюджет 1,0 мс (major ревью M46-FIRE-01); ранний выход снимает 50 МБ аллокации до первого пожара. Это необходимый фундамент FIRE-02..04, а не сложность ради механики. |
| loop/balance | 4 | Усиливает «Выживание» (конечное окно жара/дыма, firebreak, вода) и «Рост» (расчистка огнём с ценой в брёвнах); новых решений игроку сама задача не добавляет и ничего не дублирует — это API-подготовка. Остывание 100 dk/s = 48 шагов от пика 773 К до комнаты (≤60 acceptance), 4/24 с firebreak не тронуты. Плюс: лимит 16384 недостижим текущим лесом; минус: при переполнении (будущее сплошное горючее/мод) лишние тайлы остаются горячими навсегда — спека §4.2 это принимает. |
| ux/clarity | 4 | Заголовок подробно описывает модель M47 (cooldown, `hot_`, битсеты, пустой шаг, память), комментарии в горячем пути объясняют порядок проверок и dirty-чанки; имена единиц (`_dk_per_s`, `_tiles`) соответствуют §4. Минусы: комментарий `hot_tiles()` «негорящих» расходится с частичным `douse()`; evidence назван `.worktree` вместо sha, `tasks/M47/fire_cooling.yaml` остаётся `state: draft` без полей `evidence`/`critic`, zone-check лога нет. |

## code

```text
[blocker] —

[major] src/world/fire/fire_system.hpp:472-476, 581-582 и
    fire_system.cpp:435-465, 485-532 — `HotEntry` хранит сырой `Tile*`, а
    `ensure_grid()` (`:1005-1008`) сбрасывает `hot_` только при смене
    `size_`. Сценарий A (подмена мира): `FireSystem fire; World w1;
    w1.size={8,4,2}; fire.douse(w1,{1,0,0},2);` (тайл > room → в `hot_`),
    затем `World w2; w2.size={8,4,2}; fire.tick(w2);` — `size_` совпадает,
    `ensure_grid` выходит рано, `cool_hot` (`:511, 525, 529`) пишет
    `tile->temperature_dk` напрямую в `Tile*` без `World::at`/`w2`: если w1
    жив — молча охлаждает тайлы **старого** мира, а в w2 жар не остывает;
    если w1 уже уничтожен — use-after-free. Ровно этот путь в main:
    `world_ = std::move(generated)` (`src/main.cpp:2237`) удаляет старый
    `World::Impl`; когда `M47-FIRE-02` добавит `FireSystem` членом, новый
    мир/загрузка того же размера без `fire_.reset()` уронят/испортят
    `hot_`. Сценарий B: смена размера A→B→A без `reset()` — `TileGrid`
    дважды пересоздаётся, `size_` снова совпадает, указатели битые.
    Исправить в этой задаче до интеграции: (1) хранить в `HotEntry` позицию
    `Vec3i pos` (и слот) и брать тайл через `world.at(pos)`/`Chunk*`, либо
    (2) детектировать смену мира/сетки (например, сравнивать `world.impl`
    и счётчик поколений `TileGrid` в `step_once`, сбрасывая `hot_`), плюс
    явно закрепить в шапке предусловие «FireSystem не переживает
    World/смену `size` без `reset()`» и вызвать `fire_.reset()` в
    `new_game`/`load` (`M47-FIRE-02`). Закрывается отдельным действием
    оркестратора (action 1), не блокер для модульных тестов M47-FIRE-01.

[minor] src/world/fire/fire_system.cpp:477-483, 594-596 — `sync_hot()`
    добавляет тайл в `hot_`, если он > room, не проверяя, что он не горит.
    При частичном `douse()` по горящему тайлу (`entry.water <
    douse_extinguish_water`: например `douse(pos, 0.5)` при пороге 1.0 или
    `douse_extinguish_water > units`) ячейка не тушится, но `sync_hot`
    кладёт её в `hot_`: `hot_tiles()` считает **горящий** тайл вопреки
    комментарию `fire_system.hpp:381` «негорящих», он занимает место в
    лимите `max_hot_tiles` (16384 таких вызовов забьют список) и
    `cool_hot` его пропускает. Проверять в `sync_hot`, что ячейка мертва
    (`index_.empty() || index_[slot]==0 || !cells_[index-1].alive`), иначе
    `remove_hot(slot)`; добавить тест `partial_douse_burning_not_hot`.

[minor] src/world/fire/fire_system.cpp:438, 485-489 — инвариант
    `hot_tiles() <= max_hot_tiles` не держится при изменении кноба между
    тиками (FireOptions документирует «меняются между тиками»): после
    пожара с 1000 горячих `set_options({max_hot_tiles=10})` даёт
    `hot_tiles()==1000`; `max_hot_tiles=0` на лету останавливает
    `cool_hot` (`:486`) и навсегда пиннит `hot_` (остывание выключено, но
    `hot_tiles() > 0`). Либо клампить/чистить хвост в `set_options`/начале
    `step_once`, либо явно записать в шапке, что кноб задаётся до первого
    douse/ignite и на лету не уменьшается.

[minor] src/world/fire/fire_system.cpp:444-450, 477-483 — при
    `cooldown_dk_per_s == 0` (дефолт M9/M46) `hot_` всё равно наполняется:
    первый же conduct/douse резервирует 16384 `HotEntry` (24 Б ≈ 393 КБ) +
    SlotMap на 32768 слотов (12 Б ≈ 393 КБ) ≈ 0,8 МБ и держит их после
    `reset()` (`clear()` не освобождает capacity); после любого пожара
    `step_once` уже не попадает в ранний выход (`:710`), т.к. `hot_`
    непуст, и каждый тик гоняет `ensure_grid`/`decay_smoke`/`evaporate`/
    `cool_hot` (O(1), но зря). Либо не регистрировать `hot_` при
    `cooldown_dk_per_s <= 0` (и поправить собственный тест `cooldown zero
    keeps tiles hot`, который сейчас требует `hot_tiles() >= 1`), либо
    записать это как сознательную цену за честный `sc_fire_hot`.

[minor] tests/world/fire/test_fire_cooling.cpp:171-211 — проверка
    «мёртвая ячейка после douse() вне шага не в hot_» замаскирована
    полным списком: `max_hot_tiles == 3` и без того отсекает 4-ю запись,
    так что тест не отличит корректный код от того, что добавил бы
    потушенный тайл. Сделать запас в списке (`max_hot_tiles = 10`,
    налить 3, затем douse по горящему) и проверить
    `hot_tiles() == 3` (или 1, если тайл до комнаты) + отдельный кейс
    `douse` до комнаты → `hot_tiles()` не растёт. `:240-265` (пустой шаг)
    не наблюдает выделение `index_` — это недоказуемо снаружи, но можно
    закрепить поведением: много пустых `tick()`, затем первый `ignite`
    работает, а `active_tiles/damp_tiles/hot_tiles/tile_fuel_overrides`
    остались 0. Нет тестов: частичный `douse()` по горящему, подмена
    `World` того же размера, уменьшение `max_hot_tiles` на лету, сброс
    бита `tile_fuel` при `set_tile_fuel(..., kNoTileFuel)`/0→>0 и
    испарении `damp` (что сосед снова зажигается), `kInvalidTemperatureDk`
    в `hot_`.

[minor] tests/world/fire/test_fire.cpp:279-280, 370-371 — Release-порог
    `p95 < 1.0 мс` проверяется по одному прогону из 30 сэмплов; на шумной
    машине этот же тест иногда даёт p95 > 1.0 (повторные прогоны
    0.57–0.91 мс), т.е. возможен флейк CI. Само число не менять молча:
    по D-023 послабление порога — только новой записью D-024+ и
    perf-логом; `M47-CI-PERF`/evidence должен переснять серию прогонов
    (и можно увеличить число сэмплов/брать p95 по серии, не ослабляя
    бюджет).

зона: ok — src/world/fire/fire_system.{hpp,cpp},
      tests/world/fire/{CMakeLists.txt,test_fire.cpp,test_fire_cooling.cpp,
      test_fire_suppression.cpp}, tasks/evidence/M47-FIRE-01.worktree.*.log;
      include/contracts/**, data/schema/**, src/save/** не тронуты.
тесты: по acceptance ok — остывание ≤60 шагов (burned-out/сосед/
      extinguished), cooldown 0, лимит и 0=max_hot_tiles, пустой шаг,
      бенч 10k+16k×3 Debug/Release, очередь 10k×600 repeat=4, регрессия
      douse→ignite; не хватает кейсов из minor выше (частичный douse,
      подмена World, уменьшение лимита, сброс битсетов, dead-cell без
      полного списка).
риски: (1) сырой `Tile*` + `ensure_grid` только по `size_` — ловушка для
      M47-FIRE-02 при `world_ = std::move(generated)`/load (нужен
      `fire_.reset()` или отказ от указателей); (2) порог «≤60 шагов»
      верен для showcase-wood (пик +4800 dk) — материал с нагревом
      > +6000 dk (или бенчевые 60000 dk) при 100 dk/s остывает сотни
      шагов, т.е. это свойство чисел дерева, а не гарантия API;
      (3) переполнение `max_hot_tiles` оставляет лишние тайлы горячими
      навсегда (спека §4.2 принимает, но при будущем сплошном горючем это
      «вечное горячо» без остывания); (4) `mark_tile_dirty` кеширует dirty
      на 16³-чанк в пределах шага и полагается на то, что
      `TileGrid::mark_dirty` ставит только чанк-флаг (сейчас так,
      `tile_grid.cpp:136-144`; при появлении tile-level dirty кеш станет
      потерей обновлений); (5) `cool_hot` помечает dirty все чанки с
      `hot_`-записями, даже если все они ещё горят и пропущены циклом —
      лишняя нагрузка на рендер/стриминг; (6) сырой `Tile*` жив только
      потому, что чанк с hot-тайлом всегда помечен dirty и при LRU-вытеснении
      уходит в spill без освобождения Chunk; путь, который зарегистрирует
      hot без mark_dirty, сломает LRU (см. major).
```

## design

```text
[minor] Переполнение `max_hot_tiles` (>16384 горячих негорящих тайлов):
    новые тайлы не регистрируются и остаются горячими навсегда (никакого
    LRU/round-robin), `get_tile_info`/`desc` будут вечно показывать
    «горячо» на таких тайлах. В витрине M47 недостижимо (лес 1–4 дерева на
    очаг, только Wood), но при появлении сплошного горючего (трава/торф,
    §6) или мода с большим пожаром это читается как баг: лес выгорел, а
    пятно «горячо» не остывает. Спека §4.2 этот край принимает; на
    будущее — кольцевая замена/частичное остывание или honest-флаг
    «overflow» в статусе, а не тишина. Альтернатива на сейчас: не менять,
    зафиксировать в §8 как известный край.

[minor] Окно «горячо» (threshold 3332 dk в `get_tile_info`) живёт после
    выгорания ~44–48 с (7732→2932 при 100 dk/s), тогда как ожог жителей
    считается только по **горящим** ячейкам (`step_once` BurnHazard внутри
    цикла `cells_`), т.е. остывающий тайл уже безвреден, но курсор/desc
    ещё полминуты пишет «горячо». Игрок может потратить воду на
    безвредный тайл или решить, что пожар ещё идёт. Спека фиксирует и
    100 dk/s, и порог 3332, так что это не выход за рамки задачи —
    проверить на плейтесте M47-FIRE-02: если путает, либо ускорить
    остывание, либо показывать «горячо» только пока тайл опасен
    (`>= burn_hazard_dk`/горит), отдельной записью D-0NN.

нужность: высокая — без остывания витрина FIRE-02 оставляла бы тайлы
    горячими навсегда (спека §4.2 «баг витрины»), `sc_fire_hot` §5.4
    нечем считать, а 16k `damp_`/`hot_`/`tile_fuel_` в цикле соседей
    выбивали бы 1.0 мс (major M46-FIRE-01); ранний выход снимает 50 МБ
    `index_` до первого пожара. Это необходимый фундамент FIRE-02..04,
    а не сложность ради механики.
игровой цикл: усиливает «Выживание» (огонь/дым/мокрость имеют конечное
    время, вода — делимый ресурс, firebreak 4/24 с работает) и «Рост»
    (расчистка огнём с ценой в брёвнах); сам по себе API новых решений
    в минуту не добавляет — решения дадут `9`/`Z` и молния в FIRE-02/03,
    а эта задача лишь делает их цену и последствия видимыми и
    ограниченными по времени. Ни один шаг не дублирует: дым/мокрость
    уже были у M9/M46, здесь они перестают быть вечными.
баланс: новых рычагов нет; 100 dk/s даёт 48 шагов от пика 773 К до
    комнаты (≤60 acceptance), `burn_hazard_dk`/`douse_*` не менялись,
    лимит 16384 недостижим текущим лесом (1–4 дерева на очаг). Список
    hot_ не даёт «бесплатного» тушения: остывание не трогает горящие
    ячейки; вода/брёвна/время жителя — по-прежнему цена из §3.
фан: руками игрок в этой задаче ничего не делает (витрина появится в
    FIRE-02/03); осязаемый эффект — пожар конечен, «горячо»/дым
    исчезают, и у игрока есть понятная причина тушить очаг раньше, чем
    он разойдётся. Решений в минуту не меняет.
упростить: можно не вести `hot_` при `cooldown_dk_per_s == 0` —
    список и резерв ~0,8 МБ тогда не нужны в дефолтной M9/M46-конфиге
    (см. minor по памяти), оставив `hot_tiles()` честным только для
    включённого остывания; остальное — битсеты damp/fuel и dirty-чанки —
    это 80% ускорения горячего пути за 20% кода, их трогать не надо.
выбросить: выбрасывать нечего; `SlotMap::reserve` и правка порога
    `put` (`>=`→`>`) оправданы отказом от rehash на 16384-й вставке.
```

## verdict

`approve`

Блокеров в `code`/`design` нет, acceptance 1–5 выполнены (пункт 2 — с
оговоркой про частичный `douse()`/уменьшение `max_hot_tiles` на лету).
`major` про сырой `Tile*` в `HotEntry` (lifetime/подмена `World` того же
размера, `main.cpp:2237`) закрывается действием 1 оркестратора до/внутри
`M47-FIRE-02`; остальные замечания — minor.

## actions

1. Кодер FIRE/оркестратор (до интеграции `M47-FIRE-02`): убрать сырой
   `Tile*` из `HotEntry` — хранить `Vec3i pos` и брать тайл через
   `world.at(pos)` (или детектировать смену мира/сетки по `world.impl`/
   поколению `TileGrid` и сбрасывать `hot_`), плюс вызвать `fire_.reset()`
   в `new_game`/`load`; закрепить тестом «World того же размера создан
   заново после douse/горячего тайла → `tick` не трогает старый мир и не
   падает, новый остывает».
2. Кодер FIRE: закрыть краевые инварианты `hot_` — в `sync_hot` не
   добавлять горящую/живую ячейку (частичный `douse()`), при
   уменьшении `max_hot_tiles` на лету клампить/чистить хвост (или
   задокументировать «только до первого ignite/douse»), не наполнять
   `hot_` при `cooldown_dk_per_s <= 0` (или явно записать цену памяти) и
   поправить комментарий `hot_tiles()`; добавить тесты:
   `partial_douse_burning_not_hot`, уменьшение лимита, сброс бита
   `tile_fuel` 0→>0/снятие override, испарение `damp` → сосед снова
   зажигается, `kInvalidTemperatureDk` в `hot_`, dead-cell при
   `max_hot_tiles` с запасом.
3. Исполнитель проверки/оркестратор: переснять evidence под sha
   `tasks/evidence/M47-FIRE-01.f7ddea6.{build,test,bench,release}.log`
   точными командами `checks` (с `bash scripts/configure-task.sh`), добавить
   zone-check лог и повторные Release-прогоны (p95 0.57–0.91, иногда >1.0
   на шумной машине — зафиксировать серию в логе `M47-CI-PERF` без
   молчаливого изменения порога, D-023: любое послабление только новой
   D-024+); обновить `tasks/M47/fire_cooling.yaml` (`state`, `evidence`,
   `critic.report`).

## evidence

- `tasks/evidence/M47-FIRE-01.worktree.build.log` — rc 0, команда
  `cmake --build build/tasks/M47-FIRE-01 --target world_fire
  world_fire_tests -j 2`, хвост `ninja: no work to do` (пересборки нет,
  но release/bench-логи снимают уже новый бинарь).
- `tasks/evidence/M47-FIRE-01.worktree.test.log` — rc 0,
  `ctest --test-dir build/tasks/M47-FIRE-01 -R fire --output-on-failure`:
  1/1 `world_fire` Passed 2.83 s, 100% tests passed, дата 22:36:53.
- `tasks/evidence/M47-FIRE-01.worktree.bench.log` — rc 0, Debug-прогон
  `world_fire_tests`: 10k avg 4.366/p95 4.814 ms, filled damp+hot+fuel
  avg 4.689/p95 4.764 ms, wind+smoke avg 4.586/p95 5.058 ms (бюджеты
  10.0), 31 test case, 67199 assertions.
- `tasks/evidence/M47-FIRE-01.worktree.release.log` — rc 0, Release-прогон
  `build/tasks/M47-FIRE-01-release`: 10k p95 0.591 ms (avg 0.524),
  filled damp+hot+fuel p95 0.635 ms (avg 0.578), wind+smoke p95 0.595 ms
  (avg 0.558, бюджет 5.0), бюджеты 1.0/1.0, 31 test case, 67199
  assertions, дата 22:37:20.
- `docs/design/m47-fire-showcase.md` §4.2/§7.1/§10.2, `DECISIONS.md`
  D-010/D-011/D-005/D-017/D-023, `docs/PERFORMANCE.md` §2,
  `src/world/tile/tile_grid.{hpp,cpp}`, `src/main.cpp:2237` — сверка
  чисел, семантики и границ.
