# Статус проекта — 2026-12-16

## Коротко

- **85/85 тестов** зелёные в Debug **и** под ASan/UBSan; ASan/UBSan
  прогоняется через `scripts/ci.sh` (сборка, тесты, схемы, данные, задачи,
  clang-format, Godot headless 0 ERROR + headless selftest панелей
  `SELFTEST OK`). Полный `scripts/ci.sh` зелёный, последний лог —
  `tasks/evidence/m47-followups.ci.log` (ранее `m46-rework.ci.log`).
  **339 дефов / 19 схем**, smoke **PANELS18 OK**, проба `get_dialogue`.
- **Демо играбельно в DF-стиле**: мир **256×256×192** (surface z=160), tick
  20 Гц, save/load, назначения, стройка, добыча/лента/плавка, колония, семьи,
  домашние животные, культура, фауна, погода, события, торговля, аудио.
- **UI (M12–M14, M17–M20, M29, M32-UI-05, M35-UI-01, M36-UI-02)**: fullscreen
  1440×900, карта в рамке, `TopBar` (дата, Report, погода, сезон,
  температура), правое кликабельное меню, нижний лог и статус, **18 панелей**
  `U K E V C F G Y M N T O ? J L P I Q` (в т.ч. `L` — правосудие, `P` —
  животные, `I` — культура, `Q` — разговор, `J` — хозяйство: еда/вода, рост
  культур, беременности и очередь лечения). Курсор рисуется фоном в C++ по
  точной дробной сетке (`advance ≈ 9.03`), зум `Ctrl`/`Shift`+колесо,
  панорама `MMB`/`RMB`, клик по жителю центрирует камеру; `Shift+L` — load.
- **DF-глифы**: `♠` деревья, `≈` вода, `"` трава, `*` руда, `☺` житель,
  `☻` рейдер, `+` дверь, `>` лестница, `♣` грядка (**зелёная** — растёт,
  **жёлтая** — зрелая, **серая** — мёртвая); добавлены фоны воды,
  детерминированные деревья/валуны и CP437-диапазон `♣♠≈☺☻`.
- **Назначения и стройка (M14–M15, M23, M27–M28)**: `1/2/3/4/5/6/7` (+ режим 8) +
  драг ЛКМ → dig/chop/build-wall/build-door/build-floor/build-ramp/remove/
  farm (лимит 512 тайлов); стена 2 камня, дверь/пол/лестница — 1 камень; снос
  возвращает материалы **только за player-built** (M28: флаг построенного).
- **Добыча и склад (M16, v4)**: выход буровых делится между складом и лентой,
  `sc_stone` растёт; sidecar v4 сохраняет камень/дерево.
- **Погода, петиции, семьи (M13, M22, M32-FAM-04, M33-FAM-05)**: `WeatherSystem` +
  `EventGenerator` (`F1`/`F2`, `event_log`), `FamilySystem` + `RelationshipGraph` —
  пары по взаимному мнению ≥ 50, редкие беременности/роды, горе при смерти
  родителя (`sc_families/sc_children/sc_births`). Взрослые дети (adult) выходят
  из `children`, допускаются в пары и не растут; `adult` при restore выводится
  из возраста (`age_days`), флаг сейва игнорируется (M33-FAM-05);
  `max_children = 512` блокирует роды. Еда/вода — **фиксированный подвоз**
  (12 еды/сутки + урожай ферм, 30 воды/сутки; M33-BAL-01), от населения не
  зависят.
- **Аудио (M21, M29)**: процедурный эмбиент + сигналы raid/death/petition
  (`godot/audio/ambient.gd`); ObjectDB leak устранён (stop + 60 мс +
  `stream=null` + `free`); громкость −28 dB/mute (`F10`), не персистится.
- **Мир (M24)**: 256×256×192, генерация ≈ 2.3 с, save 192 МБ ≈ 0.5 с,
  load ≈ 1 с, заставка генерации.
- **Цели (M25)**: 10 целей колонии (население 10/50/100/500, камень 500/1000,
  слитки 100/500, семьи 5, пережить рейд), проверка раз в сутки, один раз
  фиксируется и пишется в `event_log_`; `sc_milestones_done`,
  `milestone_text`/`milestone_done`, панель `O`.
- **Save v9–v13 (M16, M19, M21, M26–M28, M31, M32-SAVE-05, M33-SAVE-06,
  M34-SAVE-07, M36-SAVE-08, M37-SAVE-09)**: sidecar хранит v4 позиции, Body/Health, `sc_*`,
  еду/воду, камень/дерево; v5 — петицию, `event_log`, могилы; v6 — браки и
  детей (индексы + `age_days`); v7 — ключи грядок; v8 — состояние культур;
  **v9** — рёбра отношений (индексы жителей, `opinion`, `flags`, cap 200000),
  браки с `days_married`/`married_tick`/`expectant`/`pregnancy_days`, дети с
  `focus` + **38 треков xp** + флаги смерти родителей; **v10** — домашние
  животные (id/kind/role/health/hunger/tameness/tame/guarding/pos) и места
  культуры (kind/quality/upkeep/active/pos), записи сортируются (животные по
  сырому id, места по `kind,pos`) — файл байт-детерминирован; **v11** — до
  **2048** последних judged-дел (type/verdict/damage/tick/индексы участников/
  свидетели/улики) и `prison_until_` по жителям; **v12** — память отношений
  `(a, b, weight, tick, event)`, cap **100000**, сортировка; применяется
  последней, после восстановления рёбер; v12 отклоняет повтор `(a, b)` в
  памяти. **v13** — кулдаун разведения — `u32 count × {u32 id,
  f32 breed_cooldown_days}`, cap **512** животных (v10-блок 64 → 512, стадо до
  `max_animals = 500` влезает), id обязан быть среди животных v10, кулдаун
  0..10000 (NaN reject), применяется после стада и до первого `tick_day`;
  v1–v12 читаются с `cooldown = 0`.
  `restore_marriage`/`restore_child`/`apply_saved_fauna_culture`/
  `apply_saved_justice`; v1–v12 читаются (у v12 нет блока кулдауна, в v11 нет
  памяти отношений — граф без воспоминаний). `sc_relationship_edges`,
  `sc_pregnancies`,
  `sc_relationship_memories`.
  `setup_work()` в `load()` пересоздаёт `worker_ids_` 1:1 с `residents_`.
- **Безопасность save (M32-SAVE-05)**: все проверки `in.good() || in.eof()` в
  `load_demo_state` заменены на строгий `in.good()` — обрезанный файл
  (`head -c size-10`) отклоняется; дубликаты ключей грядок в v8 отклоняются;
  save байт-детерминирован (сортировка `farms_`/`crops_`/`relations_` и
  v10-блоков `animals`/`venues`).
- **Перф 1000 жителей (M32-PERF-02)**: 1000 отдельных Body (656 KiB) + 4000
  рёбер/1000 воспоминаний; p50 **0.505–0.508 мс**, p95 **0.524–0.529 мс**
  Debug при бюджете 5 мс; `family` — 0.021 мс/день; память между прогонами
  не растёт.
- **Фермы и культуры (M27–M28, M31-INT-01)**: kind **7** (в UI режим **8**)
  размечает грядки в `farms_`; `CropState` (`src/sim/food`: вода/почва/мороз/
  урожай) — пшеница, овощи, семена + 3 рецепта + ru/en (10 новых дефов).
  В витрине рост от `soil_moisture`/`crop_growth_multiplier`; укрытые грядки:
  комнатная температура, множитель не ниже 0.5, `growth_per_day 0.45`; зрелая
  даёт **3 еды** и пересаживается. Статус: `sc_crops/sc_crops_mature/
  sc_crops_dead/sc_crop_growth`; глиф `♣` зелёный/жёлтый/серый. **save v8**.
- **M30 (модули + тесты)**: захват/освобождение/истечение работ; направленные
  соцсобытия и забывание; сводки могил; очередь лечения по триажу (1000
  раненых 0.08 мс); резервы складских зон (10k операций 1.44 мс); события
  DiseaseOutbreak/CropBlight; обучение/ржавчина навыков; затухание мыслей;
  история цен 30 дней/тренд/объём; justice `report_assault`/`auto_trial`
  (1000 дел 0.1 мс); Archive-хелперы (10 МБ 10.8 мс).
- **M31 (модули + тесты)**: животные (приручение/кормление/охрана, 1000
  животных 0.012 мс/день); культура (храмы/таверны/искусство/праздники);
  восстановление браков/беременностей/детей из save (1000+1000 ≈ 1.1 мс
  Debug); ru/en для болезней/порчи; пример мода `mods/example_crops`
  (item+recipe+Lua `on_load`/`on_tick`, hot reload).
- **Домашние животные и культура в витрине (M32-INT-03)**: 6 животных
  (2 козы, 2 курицы, 2 собаки-охранника) через `AnimalSystem`; кормление
  **1 едой/животное** при `hunger > 0.5`, `tameness` растёт до порога **0.6**
  (приручение); собака лает на волка/рейдера, жители рядом получают Safety;
  3 места культуры (храм/таверна/арт) дают ежедневный mood/social бонус и
  редкие праздники; глифы `g`/`c`/`d`/`D`/`H`/`t`/`A` и `get_tile_info`;
  `sc_animals/sc_wild/sc_tamed/sc_culture_bonus/sc_festivals`; в sidecar
  **v10** животные и места культуры сохраняются (для v1–v9 пересоздаются
  детерминированно).
- **Животные: продукция и разведение (M33-ANIMALS-04)**: `AnimalDayResult
  tick_day` отдаёт **молоко коз** и **яйца кур** (`floor(days)` единиц за
  полный день), голодные (`hunger01 ≥ 0.8`) и больные (`health01 ≤ 0.3`) не
  дают, собаки/волки — ничего; `breed(a, b, child_id)` — только пара сытых
  (`hunger01 ≤ 0.5`) домашних одного вида (не волк), кулдаун
  `breed_cooldown_days = 3` дня у обоих родителей, лимит
  `max_animals = 500`, потомок с `tameness01 = 0.2`; 1000 животных
  **0.008 мс/день**.
- **Правосудие: убийство (M33-JUSTICE-03)**: `CrimeType::Murder` (тяжесть
  **3**), `report_murder` фиксирует `damage = 1.0`; рекомендованный приговор
  — **Exile** при достаточных уликах, **Acquit** при недостатке; шок колонии
  `kMurderColonyShock = −25` даже при справедливом приговоре; 1000 дел
  **0.074 мс** (M33-JUSTICE-03; в витрине дело заводится через M34-INT-01).
- **Животные и убийства в витрине (M34-INT-01/INT-02, M34-UI-07)**:
  `AnimalDayResult` из `tick_day` отдаёт молоко/яйца в `sc_food_stock_` и
  счётчики `sc_milk`/`sc_eggs`; смерть жителя в пределах **200 тиков** после
  укуса волка или удара рейдера заводит дело `Murder` (`sc_murders`,
  нападавший — внешний, приговор к нему не применяется). Раз в **3 игровых
  суток** разводятся пары коз/кур (приручены, `hunger01 < 0.5`,
  `health01 > 0.5`), id потомка `0x71000000 + births`, `tameness01 = 0.2`;
  проба 30 дней: domestic **6→18**, tamed **6→14**, births **0→12**,
  milk/eggs **114/114**; save/load сохраняет **18/14/12**, после load ещё
  30 дней births **12→32** без коллизий id.
- **Правосудие в save (M34-JUSTICE-05, M34-SAVE-07)**: `restore_case`
  восстанавливает разобранные дела с дедупликацией (1000 дел **0.71 мс**
  Debug, бюджет ASan 8 мс); sidecar **v11** хранит до **2048** последних
  judged-дел (type/verdict/damage/tick/индексы участников/свидетели/улики) и
  `prison_until_`; v1–v10 читаются (дел/сроков в них нет), версия 12
  дописывает память отношений (M36-SAVE-08). Проба 30000
  тиков: `cases=909/verdicts=909` до и после load, заключённые совпадают;
  v10-файл читается (`cases=0`, animals **15**/tamed **6**).
- **Панель J (M33-UI-06, M36-UI-02)**: хозяйство показывает
  **производство/расход** еды (`sc_food_produced`/`sc_food_eaten`) и воды
  (`sc_water_produced`/`sc_water_drunk`), **рост культур**
  `sc_crop_growth` (0..1, два знака), **беременные** (`sc_pregnancies`) и
  **очередь лечения** (`sc_treatment_queue`); при отсутствии ключей — прочерк.
- **Изгнание и save-фиксы (M32-FIX-01)**: изгнание реально удаляет жителя из
  всех параллельных массивов и `WorkSystem`/очередей; v9 отклоняет дубликаты
  браков/детей/рёбер, родителя-ребёнка, мусорные `days_married`/
  `pregnancy_days`/`age_days`; спавн мигранта больше не сбрасывает очередь
  лечения; бытовые конфликты не трогают заключённых/изгнанных; битый sidecar
  не оставляет часы/seed частичного чтения.
- **Взросление (M33-FAM-05)**: `adult` при `restore_child` выводится из
  возраста (`age_days >= adult_age_days`), сохранённый флаг игнорируется.
- **Баланс еды/воды (M33-BAL-01)**: убран бесплатный +1 еда/вода за жителя;
  еда = **12/сутки + урожай ферм**, вода = **30/сутки**;
  `sc_food_produced/sc_food_eaten/sc_water_produced/sc_water_drunk`;
  миграция только при запасах **2·pop еды** и **1·pop воды** и покрытии
  производства; логирование голода — не чаще раза в день. **Без ферм еда
  убывает**, с **90 грядками** — растёт (проба ниже).
- Проба M33: без ферм за 36000 тиков food **600→548**, produced 360,
  eaten 412, pop 24; с **90 грядками** food **600→1288**, produced 1170,
  eaten 482, pop 31, `starving 0`; save/load сохраняет farms/pop/food.
- **Диалоги NPC (M35-INT-01)**: `get_dialogue()` идёт по `residents_` от
  `dialogue_index_` и берёт первого живого (`resident_vitals_[i].dead == false`),
  затем сдвигает индекс на `i+1`, поэтому подряд идущие вызовы обходят колонию
  по кругу; живых нет — пустой `Dictionary`. Вход `DialogueInput`: имя
  «житель N», роль «раненый» при открытой ране (`has_open_wound`) или «житель
  колонии», Mood из `residents_[i]`, контекст «рейд» (`raid_active_`) → «голод»
  (`Hunger < 60`) → «обычный день», `created_tick = clock_.tick`. Реплика —
  чистая `dialogue_fallback(ru)` из `src/ml/dialogue`: без `MlClient`,
  `base_url` и сети, детерминирована при том же состоянии. `ml_dialogue`
  слинкован в `neon_depths` (CMake). Проба: 3 реплики (индексы 0,1,2), тон
  cheerful, текст непустой; рейд меняет текст.
- **Панель `Q` «РАЗГОВОР» (M35-UI-01)**: имя, тон (по Mood) и текст с переносом
  по словам (32 глифа), повторный `Q` — следующий житель, `Esc` закрывает;
  реплику отдаёт хост через `get_dialogue()` (панель проверяет `has_method` и
  показывает «диалоги недоступны», если метода нет); в правом меню строка
  `R рейд | Q разговор`; **18 панелей**.
- **Суточное затухание отношений и память ссор (M36-INT-01)**: раз в сутки до
  `form_pairs()` граф остывает — `relations_.decay(1, 0)` тянет `opinion` к 0
  на **1/день**, `tick_decay(relations_, tick, 7*1200)` забывает слабые
  записи старше **7 суток** (память не стирается быстрым 25/день). Бытовая
  ссора заводит дело **и** социальные последствия:
  `apply_social_event(... Fight, 10/6)` снижает мнение в обе стороны (жертва
  слабее: 6 против 10), `record_memory(... Fight, tick, 70/40)` пишет память
  на реальный тик; `sc_relationship_memories`. Побочный фикс: обвиняемый
  удаляется из свидетелей (он почти всегда ближайший сосед жертвы, и
  `is_valid_crime` отвергал запись целиком — бытовые дела молча не
  создавались); `report_assault` возвращает `bool` «дело создано».
  Проба 30000 тиков: `fam=5`, `edges=78`, `mem=6`, `cases=912`, `preg=1`.
- **Панель J: беременности и очередь лечения (M36-UI-02)**: хозяйство
  показывает **беременные** (`sc_pregnancies`) и **очередь лечения**
  (`sc_treatment_queue`); при отсутствии ключей — прочерк.
- **Память отношений в save (M36-SAVE-08)**: sidecar **v12** дописывает блок
  памяти графа — `(a, b, weight, tick, event)`, cap **100000**, записи
  сортируются (байт-детерминизм); память применяется последней, когда рёбра
  уже восстановлены, `sc_relationship_memories` пересчитывается от графа.
  v1–v11 читаются (память пустая). Проба: `mem=6`/`edges=78`/`fam=5`/`preg=1`
  до и после load; два save байт-в-байт; v11-файл читается с `mem=0`;
  битые `weight=0`/`event=9`/`count=100001` отклоняются.
- **Ежедневная социальная жизнь (M37-INT-01)**: раз в сутки до `form_pairs()`
  живые взрослые (не `dead`, не ребёнок, `worker_ids_ != kNoEntity`)
  разговаривают: до **32 пар/сутки**, `Talk` **3 вперёд / 2 обратно**, память
  **20/15**; окно из 32 пар сдвигается по списку взрослых каждые **14 суток**
  (эпоха от `clock_.tick`, а не `clock_.day`), поэтому в соцжизнь попадают
  новые мигранты и выросшие дети, а не только стартовые 20. Пара набирает
  взаимные 50 за ~7 дней разговоров, после чего `form_pairs()`, женатые
  пропускаются. После миграций появляются новые пары и дети (проба FIX-01:
  `fam=41`, `births=39`).
- **Честное население, вода и стены (M37-FIX-01)**: `living_count()` (живые
  `resident_vitals_` в границах `min(residents_, resident_vitals_)`) считает
  население, цели 10/50/100/500, `sc_population`, резервы/`future_pop`
  миграции и colony-лог; мёртвые не «закрывают» цель и не утяжеляют гейт.
  Вода = **30 + 20·`sc_water_`** (насос `W` даёт +20, до 110/сутки) и в
  дневной ветке, и в `production_ok` миграции — гейт «30 ≥ water_need» снят,
  рост не встаёт на 31-м жителе. Рейдеры не входят в стену/дверь и **не бьют
  через стену** (Bresenham LOS по тайлам; пол/дверь/пустота линию не
  блокируют). Проба **100k тиков / 366 грядок**: `pop=126`, `farms=366`,
  `water_gain=110`, `starving=0`, `fam=41`, `births=39`, `milestones=6`;
  wall probe: рейдеры за стеной не бьют, control без стены — **6 смертей**.
- **Ссоры, изгнание, внешние жертвы (M37-FIX-02)**: ссора снимает мнение
  **−10/−6** (жертва слабее) и пишет память `Fight` **70/40** с реальным
  тиком; `apply_social_event(Fight)` больше не используется — он давал
  −25·intensity с зажимом −100, и одна ссора обнуляла отношение. Изгнание/
  удаление чистит рёбра и память (`purge_relations_for`), кулдаун нападения
  и `dialogue_index_`. В v11 жертва вне колонии получает синтетический id
  `0x61000000+№` (с `kNoEntity` `is_valid_crime` отвергал дело и
  `restore_case` его терял), отказы `restore_case` считаются в
  `sc_justice_restore_failures_` без обрыва цикла; `Fine` платит только
  житель-обвиняемый; обвиняемый исключается из свидетелей murder-дела.
- **Save v13 (M37-SAVE-09)**: дописан кулдаун разведения животных
  (`u32 count × {u32 id, f32 breed_cooldown_days}`), cap **512** (v10-блок
  64 → 512), id из v10-блока, кулдаун 0..10000, применяется после стада до
  первого `tick_day`; v12 отклоняет повтор `(a, b)` в памяти. Проба **100k**:
  `animals=61`, `tamed=50`, `births=46` до и после load, два save
  байт-в-байт; v12-файл читается с `cooldown=0`.
- **Все рёбра в save (M37-FIX-03)**: v9-блок пишет **все** рёбра, включая
  нулевые; round-trip `edges 272→272` (было 23 — нулевые терялись, хотя это
  часть структуры графа).
- **Караваны кормят колонию (M38-TRADE-01)**: события `Trade` `Arrived`
  дают **+40 еды/+20 камня**, `Robbed` — **−30/−15**; курсор
  `trade_event_cursor_` обрабатывает только новые события (двойных начислений
  нет, после `load()` курсор встаёт на конец списка). Счётчики
  `sc_caravans/sc_trade_food/sc_trade_stone`; проба 60000 тиков:
  `caravans=4`, `food=160`, `stone=80`; save/load v13 **не повторяет выплаты**;
  `Robbed` проверен отдельным сидом.
- **Панель `T` (M38-UI-03)**: кроме караванов/контрактов/дней показывает
  поставки — `караваны`/`еда`/`камень` от караванов
  (`sc_caravans/sc_trade_food/sc_trade_stone`, отсутствующий ключ — прочерк).
- **Жители дают сдачи (M38-COMBAT-01)**: у рейдеров есть здоровье
  `raider_health_` (старт **1.0**), житель в `dist <= 1` (Чебышёв) наносит
  **0.15/тик**; убитый рейдер выпадает из `raiders_`, даёт **+5 еды/+5 камня**
  и считается в `sc_raiders_killed`. Проба с расчищенным коридором:
  **8 рейдеров убиты к tick=10860**. На дефолтном seed рейдеры упирались в
  валун и до колонии не доходили — это закрыто в **M39-RAID-01** (обход
  препятствий, см. ниже).
- **Рейды обходят препятствия (M39-RAID-01)**: `step_raiders` больше не идёт
  только по осям к цели. Цель — **ближайший живой житель в радиусе 12**
  (Чебышёв), иначе **центр колонии**; из 4 кардинальных соседей
  отбрасываются wall/door/край мира, шаг с **увеличением** дистанции
  запрещён: сначала ищется строгое уменьшение Чебышёва, если его нет —
  **равнодистанционный обход**. Tie-break детерминированный (доминирующая ось
  к цели → большее отклонение по младшей оси → меньшие y, x), рост отклонения
  по младшей оси **защищает от осцилляции**: рейдер обходит препятствие в одну
  сторону, пока главная ось не освободится. LOS удара (`raid_line_blocked`,
  Bresenham по стенам) **не изменён**. Проба `seed 20261213`, `toggle_raid`,
  **12000 тиков**: `killed=6`, `wounded=5`, `deaths=2`, `wall_raiders=0`
  (раньше рейдеры стояли у валуна и не доходили). Ограничения: 2 рейдера всё
  ещё могут застрять на сложной геометрии; алгоритм **без A***, только
  локальный обход.
- Проверки M28–M39: на момент закрытия CTest **81/81** Debug и ASan/UBSan
  (`scripts/ci.sh` `== ok ==`); актуально **85/85** (актуальные прогоны —
  `tasks/evidence/m46-rework.ci.log`), headless **0 ERROR**, smoke
  **PANELS18 OK**; **339 дефов / 19 схем**, **18 панелей**. Проба
  `get_dialogue`: 3 реплики (индексы 0,1,2), тон cheerful, текст непустой;
  рейд меняет текст.
- Проба культур: 90 грядок, зрелость на 13-й день, save/load growth 1.0
  совпадает. Проба v9: `fam=10`, `children=3`, `edges=74`, `preg=3`,
  save/load совпадает, `save1 == save2` байт-в-байт, v8 читается
  (`edges=0`), trunc/corrupt reject. Проба **v10**: save/load
  **animals=15** (9 диких + 6 домашних), `tamed=6`, `bonus 13.4` совпадают;
  два save байт-в-байт; **v9-файл читается** (farms/food/pop на месте,
  `tamed=0` до кормления). Проба **v11** (30000 тиков): `cases=909`,
  `verdicts=909`, заключённые совпадают до и после load; **v10-файл
  читается** (`cases=0`, animals 15/tamed 6). Проба животных (30 дней):
  domestic **6→18**, tamed **6→14**, births **0→12**, milk/eggs
  **114/114**; после load — **18/14/12**, ещё 30 дней births **12→32**.

## M40–M46 (2026-12-14..16)

Закрыто и смержено (логи проверок — `tasks/evidence/`, ревью —
`tasks/reviews/`, решения — `docs/design/DECISIONS.md` D-001..D-022):

- **M40 — труд и животные**: фермы/скот требуют рабочих (M40-LABOR-01),
  панель `J` показывает фермеров/пастухов (M40-UI-04).
- **M41 — модули и контент**: O(1)-индексы работ (M41-WORK-02), кражи и
  штрафы в правосудии (M41-JUSTICE-06), содержание и посещаемость культуры
  (M41-CULTURE-02), выпас и загон животных (M41-ANIMALS-05), второй пример
  мода (M41-MODDING-03), `MlConfig`/offline fallback (M41-ML-02), репа/рожь/
  серп — 321 деф (M41-DATA-01).
- **M42 — интеграция культуры** (M42-INT-01): содержание культуры учитывается
  в миграционном гейте, выплата излишков, обратимые места культуры (D-020).
- **M43 — подсистемы**: расписание смен (M43-SCHEDULE-02, approve), ТО
  станков (M43-MACHINES-02, approve, D-021), шрамы тела (M43-BODY-01,
  approve, D-004), порча еды на единой `FoodDef::spoilage_s` с аддитивным
  накоплением дробного остатка (M43-FOOD-03, approve, D-019).
- **M44 — правки по критике**: выпас без бесконечного корма (M44-ANIMALS-06,
  approve, D-001), единый дневной бюджет культуры (M44-CULTURE-03, approve,
  D-002), семенной цикл репы/серп (M44-DATA-03, approve, D-018), жёсткий
  лимит улик кражи (M44-JUSTICE-07, approve, D-003), скрипты/кросс-мод hot
  reload (M44-MODDING-04, approve).
- **M46 — свободные улучшения и закрытие ревью** (`batch m46-rework`,
  18 задач): **все 18 задач имеют `approve` и `state: done`** —
  M42-INT-01, M43-BODY-01, M43-FOOD-03, M43-MACHINES-02, M43-SCHEDULE-02,
  M44-ANIMALS-06, M44-CULTURE-03, M44-DATA-03, M44-JUSTICE-07,
  M44-MODDING-04, M46-DATA-01 (дикий хмель → эль, 339 дефов / 19 схем),
  M46-TESTDATA-01 (валидатор данных без хардкода `338`), M46-ECON-01,
  M46-FIRE-01 (D-005: `burn_hazard_repeat_ticks = 0` по умолчанию, `douse()`
  освобождает слот), M46-MED-01, M46-TEST-01 (80→85 тестов), M46-UI-01
  (прокрутка панелей, `selftest_panels.gd` в CI), M46-WORK-01.
  Полный `scripts/ci.sh` зелёный, лог — `tasks/evidence/m46-rework.ci.log`.
- **Save**: формат остаётся **v13**; v14 не начат (неразобранные дела и
  очередь лечения по-прежнему не сохраняются).

## M47 — статус на 2026-12-16

- **5 спек M47 приняты** (`docs/design/m47-*.md`: player-loop-goals,
  fire-showcase, balance-food-water, trade-market, health-scars-justice);
  в `docs/design/DECISIONS.md` **D-001..D-022 — все `accepted`** (включая
  M47-решения D-006..D-022; D-022 — явный шаг лихорадки 1 dK/тик).
- **Батч `m47-followups` закрыт: 7 задач `done` + `critic approve`**:
  `M47-MED-FOLLOWUP` (линковка `entities_body`, явный шаг лихорадки,
  ancestor-aware ампутация), `M47-DATA-FOLLOWUP` (fox/spring_flood,
  `skill:farming`, текст эля, тест-порог без 332), `M47-WORK-FOLLOWUP`
  (`retry()==false`, backoff, bench с build config), `M47-JUSTICE-FOLLOWUP`
  (граница 8+9 улик, in-memory round-trip Theft), `M47-CULTURE-FOLLOWUP`
  (фиксация бюджета после `daily_bonus`, мутации, один перф-бюджет),
  `M47-ECON-LATE` (достижимое опоздание, константы, кольцо 40 дней, кламп
  груза), `M47-UI-FOLLOWUP` (контекстный кэш `_compose`, кэш миникарты,
  Tab/resize, selftest). CI-лог — `tasks/evidence/m47-followups.ci.log`
  (Debug 85/85 + ASan 85/85, scenario, nogodot, schemas, data 339 defs,
  tasks, godot selftest 306 checks, format); отчёт reviewer —
  `tasks/reviews/batch-m47-followups.reviewer.md` (`needs work`, без
  блокеров; disposition — `tasks/batches/m47-followups.md`).
- **Волна 1 M47: 19 draft-задач** в `tasks/M47/` (`M47-FOOD-01`,
  `M47-ANIMALS-01`, `M47-ECON-TRADE-01`, `M47-ECON-MARKET-01`,
  `M47-FIRE-01`, `M47-ARCH-01` — `review`, `M47-BODY-01`, `M47-MED-01`,
  `M47-LOOP-01`, `M47-CONTENT-01`, `M47-UI-HUD-01`, `M47-UI-PANELS-01`,
  `M47-UI-START-01`, `M47-MAIN-FIRE`, `M47-MAIN-TRADE`, `M47-MAIN-HEALTH`,
  `M47-MAIN-BALANCE`, `M47-MAIN-WORK`, `M47-UI-WORKSTATUS`) + `M47-MAIN-UPKEEP`
  и две архитектурные (`M47-SCHEDULE-CONTRACT`, `M47-MODDING-CONTRACT`).
- **Новые draft-задачи по disposition reviewer** (`tasks/M47/`):
  `M47-CI-PERF` (легитимация `0eeacdb`: TSAN-допуски и Debug/ASan-бюджеты
  с перф-логом), `M47-CULTURE-EXTRA`, `M47-JUSTICE-EXTRA`, `M47-UI-EXTRA`,
  `M47-DATA-TESTCLEAN`, `M47-ECON-EXTRA`, `M47-UI-UPKEEP`,
  `M47-TEST-UPKEEP`; `M47-MED-EXTRA` не заведена — её acceptance добавлен
  в `M47-MED-01` (та же зона `tests/entities/medical/**`).
  `M47-MAIN-UPKEEP` разделён: `src/main.cpp` + `scripts/probe_m42_culture.gd`
  в основной, UI — `M47-UI-UPKEEP`, тесты — `M47-TEST-UPKEEP`.
- Всего в `tasks/M47/`: 37 YAML — 7 `done`, 1 `review` (`M47-ARCH-01`),
  29 `draft`.
- Открытые follow-ups M47: `M47-CI-PERF`, `M47-CULTURE-EXTRA`,
  `M47-JUSTICE-EXTRA`, `M47-UI-EXTRA`, `M47-DATA-TESTCLEAN`,
  `M47-ECON-EXTRA`, `M47-UI-UPKEEP`, `M47-TEST-UPKEEP`, волна 1 (19 задач),
  `M47-MAIN-UPKEEP`, `M47-SCHEDULE-CONTRACT`, `M47-MODDING-CONTRACT`;
  `FactionSystem` в витрине — вне M47 (library-only); save остаётся v13
  (следующая M47-интеграционная задача sidecar возьмёт текущую+1 по D-017).

Открытые follow-up (честный список):

- `M46-MAIN-01` (свободное улучшение витрины `src/main.cpp`) — `state: draft`,
  **не начат**.
- **Замечания reviewer `batch-m47-followups.reviewer.md`**: disposition и
  исправления YAML/доков — `tasks/batches/m47-followups.md`; `validate-tasks
  --strict` лог — `tasks/evidence/M47-CI-PERF.worktree.tasks.log`; ослабленные
  CI-пороги `0eeacdb` легитимируются отдельной draft-задачей `M47-CI-PERF`;
  пересъём evidence-логов `*.worktree.*` под `<task-id>.<sha>.<check>.log`
  остаётся косметическим хвостом в новых задачах.
- **Замечания reviewer `batch-m46-rework.reviewer.md`**: blocker и majors
  закрыты (re-review — `approve`): `M46-TESTDATA-01` имеет свой отчёт critic;
  спеки M47 синхронизированы с D-016/D-019/D-020 и номерами D-010..D-022;
  D-020 разделён на сделанное и follow-up; `tasks/batches/m46-rework.md` с
  disposition-таблицей и атрибуцией `scripts/**`/`.gitignore` закоммичен;
  остался только косметический пересъём evidence-логов `*.fix.*`/`*.worktree.*`
  под имена `<task-id>.<sha>.<check>.log` и фиксация ослабленных CI-порогов
  `items`/`family`/`trade`/`culture` отдельным perf-прогоном (см. `M47-CI-PERF`).
- Интеграция в витрину/library→main: огонь (fire wind, ожоги), рынок/цены
  (эластичность, история цен, решения по торговле), кражи
  (`report_theft` из недостачи склада), шрамы (видимость/сейв/влияние на
  работу), посещаемость культуры (visitors из `pop`), локализация `ru/en`
  в `main.cpp` и `godot/ui/**` (сейчас строки интерфейса зашиты по-русски).
- Save **v14**: неразобранные justice-дела, очередь лечения, погода,
  аудио-громкость; ускорение сохранения отношений при 1000 жителях (O(n²)).
- **Гейт C**: 500–1000 жителей в витрине, полный 30-летний цикл истории,
  `bench_1000`; остальные library-only зоны (`schedule`, `items`, `zones`,
  world-подсистемы) и UI-решения по торговле.

## Запуск

```bash
cd larp-fortress
cmake --preset debug && cmake --build build/debug -j
godot --path godot   # или GODOT_BIN=/path/to/godot godot
```

Управление в демо (DF-стиль): `1/2/3/4/5/6/7` (+ режим 8 — ферма) + драг ЛКМ —
назначения dig/chop/build-wall/door/floor/ramp/remove/farm, `D` — быстрый коп
в центре;
`Ctrl`/`Shift`+колесо — зум, `MMB`/`RMB` — панорама, клик по жителю —
центрировать камеру; `F1`/`F2` — события/погода, панели `U` жители,
`K` работы, `E` энергия, `V` здоровье, `C` хроника, `F` производство, `G` колония,
`Y` легенды, `M` карта, `N` журнал, `T` торговля, `J` хозяйство, `O` цели,
`Q` разговор (повторный `Q` — следующий житель, `Esc` закрывает), `?` помощь;
`F10` — mute аудио (громкость −28 dB, не персистится);
`Space` — пауза, `+/-` — скорость, `S`/`L` — save/load,
`[`/`]` — срез z, `R` — рейд; в правом меню `R рейд | Q разговор`.

Проверки:

```bash
./scripts/ci.sh
ctest --test-dir build/check --output-on-failure
```

## Что реализовано

| Слой | Модули/тесты | Факты |
|---|---|---|
| Ядро | ECS + views, events replay, work-stealing TaskPool, RNG streams, prof scopes, Clock, EventBus | 1000 сущностей × 1000 тиков, golden детерминизм, p95 в бюджете; replay событий и RNG-стримы детерминированы по seed |
| Данные | RegistryStore (версии), TagIndex, LocaleTable (plural), DefLoader (hot reload), Validator (diagnostics) | **339 дефов**, 19 схем, 0 unresolved; validate-schemas 19/339; ru/en локализация; data_loader перф — best-of-3 |
| Мир | TileGrid 16³, site gen (биомы/рельеф), ruins templates, global map, chunk residency, zones, path cache, ASCII renderer, save | витрина **256×256×192** (surface z=160): генерация ≈ 2.3 с, save 192 МБ ≈ 0.5 с, load ≈ 1 с, заставка генерации; 20k глифов 2.05 мс; path cache size/region g — исправлено |
| Работы | Designations, construction, hauling, JobBoard | `designate_rect` (лимит 512): dig/chop/wall/door/floor/ramp/remove/farm; стена 2 камня, дверь/пол/лестница — 1 камень, снос возвращает материалы только за player-built; переноска на станки, p95 <1 мс |
| Жители | Body/Health, Needs/Mood, NeedEffects, schedule, food, justice, family, memorial, mood breaks, skills gain/mentorship/rust, AI actions, colony events, Relationships, Utility AI | 1000 Body + 4000 рёбер/1000 воспоминаний p95 **0.524–0.529 мс** (Debug), p50 0.505–0.508, бюджет 5 мс, память не растёт; 1000 жителей p95 **0.67 мс** (Debug), AI 0.015 мс, family `tick_day` 0.08 мс, в перф-сценарии 0.021 мс/день; NeedEffects — 22 теста, p95 0.067 мс; в витрине `starving/dehydrated/exhausted`, приём пищи 40 тиков, питьё, **семьи** (M32-FAM-04: adult выходят из детей, вступают в пары, не растут, `max_children=512`); M30: направленные соцсобытия/забывание, затухание мыслей и доминирующая мысль, захват/истечение работ, обучение и ржавчина навыков — library-only; M36-INT-01: в витрине суточное затухание `opinion` (`decay(1, 0)`) и забывание памяти старше 7 суток, ссоры пишут Fight-память (70/40) и мнение через `apply_social_event` (10/6) |
| Промышленность | Items, Fluids, Machines, Mining, Logic, Belts (+ подземные), Power | 20k лент 0.196 мс; 1000 узлов 0.014 мс; 10k труб 0.34 мс; 1000 станков 0.68 мс; маршруты `Route` — 20 кейсов, p95 0.28–0.32 мс. В showcase: генератор 5 кВт + батарея, 3 потребителя 600/400/200 Вт, 2 буровые + насос, лента 16 тайлов с плавильней; добыча делится склад/лента, `sc_stone` растёт |
| Бой | Ballistics, Melee, Damage classes/Armor, Threat, Squads, Hostile tactics | 11+13+9+?+5 тестов; 200 снарядов 0.98 мс; 100 отрядов/объектов в бюджете. В витрине (M38-COMBAT-01): `raider_health_` (старт **1.0**), житель в `dist <= 1` бьёт **0.15/тик**, убитые рейдеры выпадают из `raiders_` и дают **+5 еды/+5 камня**, `sc_raiders_killed`; проба с расчищенным коридором — **8 убиты к tick=10860**. **M39-RAID-01**: `step_raiders` обходит wall/door/край (4 кардинальных соседа, цель — живой житель в радиусе 12 или центр, строгое уменьшение Чебышёва, иначе равнодистанционный обход без роста дистанции, детерминированный tie-break); LOS удара не менялся |
| Медицина | `src/entities/medical`, `src/sim/justice` | триаж, бинт/давление/жгут, антисептик, операции, заживление, причины смерти; 9 кейсов, p95 0.327 мс; кровь НЕ списывает. M30: очередь лечения по триажу с навыком врача — 1000 раненых 0.08 мс; justice `report_assault`/`auto_trial` — 1000 дел 0.1 мс, `report_murder` (`Murder` → **Exile** при уликах, **Acquit** при недостатке) — **1000 дел 0.074 мс** (M33-JUSTICE-03; в витрине murder заводится с M34-INT-01); `restore_case` с дедупликацией — 1000 дел **0.71 мс** Debug (бюджет ASan 8 мс), judged-дела и сроки тюрьмы — в **sidecar v11** (M34-JUSTICE-05/M34-SAVE-07). В showcase: рейд `R` ранит, медик бинтует, `sc_wounded/sc_treated/sc_deaths/sc_health_avg` |
| Мемориал | `src/sim/memorial` + `src/main.cpp` (M19) | при смерти создаётся `Grave` (имя/год/причина: Starvation/Illness/Violence), `sc_graves`, последняя смерть в `event_log`; ёмкость 1024, могильник не сериализуется |
| Фауна | `src/main.cpp` (M11-INT-05) | **дикая** фауна: 9 животных (4 оленя, 2 кабана, 3 волка), шаг 4 тика; волки кусают жителей через Body/Health (`Bite`, 25 Дж, cooldown 100); демо-проб 12000 тиков → attacks=287; глифы `a`/`b`/`w` |
| Животные | `src/sim/animals` (M31, M32-INT-03, M33-ANIMALS-04, M34-INT-01/INT-02) | **в витрине** 6 домашних (2 козы, 2 курицы, 2 собаки-охранника) через `AnimalSystem`, `tame = false`, старт `tameness01 = 0.1`; кормление **1 едой/животное** при `hunger > 0.5` растит `tameness` до порога **0.6**, кормит скот из общего запаса; собака лает на волка/рейдера (`guard_alert` → `event_log`), жители рядом получают Safety; глифы `g` (коза)/`c` (курица)/`d`→`D` (собака); `sc_animals/sc_wild/sc_tamed`; `tame_threshold <= 0`/NaN безопасно санитизируется; 1000 животных 0.012 мс/день; M33-ANIMALS-04: `tick_day` → `AnimalDayResult` (**молоко коз / яйца кур**, голодные не дают), `breed` с кулдауном 3 дня/`max_animals=500`/потомком `tameness 0.2`, 1000 животных **0.008 мс/день**; M34: `tick_day` в витрине **наливает молоко/яйца в еду** (`sc_milk/sc_eggs`), раз в **3 суток** разводятся пары коз/кур (`hunger01 < 0.5`, `health01 > 0.5`, id `0x71000000+births`, `sc_animal_births`), проба 30 дней **6→18** domestic / **6→14** tamed / births **0→12**; **sidecar v10** (id/kind/role/health/hunger/tameness/tame/guarding/pos; для v1–v9 пересоздаются) |
| Культура | `src/sim/culture` (M31, M32-INT-03) | **в витрине** 3 места (храм `H`, таверна `t`, искусство `A`, quality 0.8–0.9); раз в сутки применяет mood/social бонус и пробует редкий праздник (`culture_rng_` от seed, `event_log`); `sc_culture_bonus`, `sc_festivals`; **sidecar v10** (kind/quality/upkeep/active/pos, сортировка `kind,pos`; для v1–v9 пересоздаются) |
| Модинг | `src/modding/**`, `mods/example_crops` (M29) | Lua 5.4 sandbox, манифесты/зависимости, staging; пример `example_crops` — item+recipe+Lua `on_load`/`on_tick`, hot reload; в демо hot reload не подключён |
| Фермы и культуры | `src/main.cpp` (M27–M28, M31-INT-01), `src/sim/food` | kind **7** (`designate_rect`, режим 8): грядки в `farms_` (ключ `x\|y<<8\|z<<16`), лимит 512/вызов. `CropState`: вода/почва/мороз/урожай; рост от `soil_moisture`/`crop_growth_multiplier`, укрытые грядки — комнатная температура, множитель ≥ 0.5, `growth_per_day 0.45`; зрелая даёт **3 еды** и пересаживается; `sc_crops/sc_crops_mature/sc_crops_dead/sc_crop_growth`; глиф `♣` зелёный/жёлтый/серый; **save v8** (v1–v7 читаются). Проба: 90 грядок, зрелость на 13-й день, growth 1.0 после load |
| Колония | `src/main.cpp` (M11-INT-06/07, M19, M32-FIX-01, M33-BAL-01, M37-FIX-01/02) | мигранты 5–10 раз в 600 тиков до cap 1000 (Body/Health/WorkSystem); население = `living_count()` (мёртвые в `residents_`, но не в населении/целях/миграции); еда/вода **не масштабируются с населением** (M33-BAL-01): еда = **12/сутки + урожай ферм**, вода = **30/сутки + 20 за насос** `W` (M37-FIX-01, до 110), приём пищи 40 тиков (`sc_eating`, без движения), затем Hunger +35; `sc_food_produced/sc_food_eaten/sc_water_produced/sc_water_drunk`; миграция только при запасах **2·pop еды** и **1·pop воды** и покрытии производства (вода — база + насосы), голод логируется не чаще раза в день; `sc_families/sc_children/sc_births` (проба M33: `fam=10`, `children=3` к t30000; с M36-затуханием — `fam=5`; с M37-соцжизнью 100k: `fam=41`, `births=39`); браки/дети/отношения в sidecar **v9** (`sc_relationship_edges`, `sc_pregnancies`), память отношений — в **v12** (M36-SAVE-08); суточное затухание отношений и память ссор (M36-INT-01, `sc_relationship_memories`; проба t30000: `edges=78`, `mem=6`, `cases=912`, `preg=1`); изгнание удаляет жителя из всех массивов, очередей, графа отношений/памяти, кулдауна и `dialogue_index_` (M32-FIX-01, M37-FIX-02) |
| Экономика | Market (elasticity), Trade graph/Caravans, Factions + diplomacy, price history | 49 товаров; 100 караванов 0.0019 мс/день; 20 фракций 0.015 мс/день; M30: история цен 30 дней, тренд и объём — library-only, в UI не выведена |
| Торговля | `src/economy/trade` | полный цикл каравана, маршрут/опоздание, delivery с товаром, ограбление проваливает Delivery/Escort; p95 0.0188 мс/день. В showcase: 2 каравана + 1 контракт, `advance_day` по суткам, панель `T` показывает караваны/контракты/дни. **M38-TRADE-01**: `Arrived` → **+40 еды/+20 камня** в склад, `Robbed` → **−30/−15**; курсор `trade_event_cursor_` (только новые события, без двойных выплат, после load — конец списка), `sc_caravans/sc_trade_food/sc_trade_stone`, проба 60000: `caravans=4`, `food=160`, `stone=80` |
| Среда | Fire (wind), Gas (vent), Pressure, Radiation, Weather, Ruins | 10k огня/газа/радиации и 40k жидкостей в Debug-бюджетах; `WeatherSystem` тикает в витрине (kind/temp/wind/precip в статусе, `TopBar`), radiation dose getter исправлен |
| История-lite | `src/worldgen/history` | 30 лет: поселения/фракции/войны/эпидемии/миграции + имена; не перезаписывает размеченную карту. В showcase: карта 256×256, seed 20261213 → **21 событие**, 7 фракций, 6 поселений |
| Легенды | `src/worldgen/legends` | герои/артефакты/осады + sagas из `HistoryResult`, 7 тестов, 10k событий < 20 мс; в showcase: `legend_heroes/artifacts/sieges/recent` = 7/6/1 |
| ML | `src/ml/*` | classify (LRU, resync, RU/EN fallback) + command router + dialogue; dialogue fallback выведен в витрину `get_dialogue()` (M35-INT-01), `MlClient`/HTTP не создаются; classify/command router — library-only |
| Диалоги | `src/main.cpp` (M35-INT-01), `src/ml/dialogue` | `get_dialogue()`: круговой обход живых `residents_` от `dialogue_index_`, `DialogueInput` (имя, роль «раненый» при открытой ране, Mood, контекст рейд/голод/обычный день), чистая `dialogue_fallback(ru)` → `{name,text,tone,index}`; `ml_dialogue` слинкован в `neon_depths`; без ML-клиента и сети; проба 3 реплик (0,1,2), тон cheerful, рейд меняет текст; панель `Q` — M35-UI-01 |
| Save | `src/save/**` | координатор сейвов, `Archive::bytes`, world round-trip; sidecar витрины **v13** (v4: позиции, Body/Health, `sc_*`, еда/вода, `trade_days`, камень/дерево; v5: pending-петиция, `event_log`, могилы; v6: браки и дети индексами + `age_days`; v7: ключи грядок; v8: ключ+flags+`planted_tick`+growth; v9: рёбра `opinion/flags` (cap 200000), `days_married`/`married_tick`/`expectant`/`pregnancy_days`, фокус и 38 xp-треков детей + флаги смерти родителей; v10: домашние животные — id/kind/role/health/hunger/tameness/флаги tame/guarding/pos, места культуры — kind/quality/upkeep/active/pos, сортировка животных по сырому id и мест по `(kind,pos)`; v11: до 2048 последних judged-дел — type/verdict/damage/tick/индексы участников/свидетели/улики — и `prison_until_` по жителям; v12: память отношений — a/b индексы, weight/tick/event, cap 100000, сортировка, применяется последней после рёбер; v13: кулдаун разведения — u32 count × {u32 id, f32 breed_cooldown_days}, cap 512, id из v10-блока, 0..10000, применяется после стада до первого `tick_day`); v1–v12 читаются (v13 без блока — cooldown=0; в v11 нет памяти отношений — граф без воспоминаний; животные/культура есть, для v1–v9 пересоздаются), недостающие грядки досаживаются; строгий `in.good()` — trunc/corrupt/дубликаты ключей reject; v9 отклоняет дубликаты браков/детей/рёбер, родителя-ребёнка и мусорные `days_married`/`pregnancy_days`/`age_days`, `adult` выводится из возраста (M32-FIX-01, M33-FAM-05); v10 отклоняет count > 512, kind/role/flags/доли вне диапазона, позиции вне мира и дубли id животных; v11 отклоняет type/verdict ≥ Count, индексы вне границ, witness/evidence сверх лимитов, damage вне 0..1, count > 2048 и размер блока тюрьмы ≠ населению (M34-SAVE-07); v12 отклоняет weight=0/event вне диапазона/пустые индексы/повтор `(a, b)`/count > 100000 (M36-SAVE-08, M37-SAVE-09); v13 отклоняет count > 512, id вне v10-блока, повтор id и кулдаун вне 0..10000/NaN; битый sidecar не оставляет часы/seed частичного чтения; байт-детерминизм (`farms_`/`crops_`/`relations_`/`memories`/`animals`/`venues`/дела по порядку регистрации); `setup_work()` восстанавливает `worker_ids_` 1:1 с `residents_`; мир 192 МБ ≈ 0.5 с/1 с |
| Цели | `src/main.cpp` (M25) | 10 milestones (население 10/50/100/500, камень 500/1000, слитки 100/500, семьи 5, пережить рейд), проверка раз в сутки, одноразовая фиксация + `event_log`; `sc_milestones_done`, `milestone_text`/`milestone_done`, панель `O`; в sidecar не сохраняются |
| Аудио | `godot/audio/ambient.gd` (M21, M29) | процедурный эмбиент + сигналы raid/death/petition, `F10` — mute; ObjectDB leak устранён (stop + 60 мс + `stream=null` + `free`); громкость −28 dB, не персистится |
| UI | Godot DF-демо + `ui_bridge` | fullscreen 1440×900, карта в рамке, `TopBar` (дата/Report/погода/сезон/темп), правое кликабельное меню, нижний лог/статус, **18 панелей** `U K E V C F G Y M N T O ? J L P I Q` (в т.ч. `L` — правосудие, `P` — животные, `I` — культура, `T` — торговля с поставками караванов: `sc_caravans/sc_trade_food/sc_trade_stone`, M38-UI-03, `Q` — разговор: имя, тон, текст с переносом, повторный Q — следующий, Esc закрывает, M35-UI-01, `J` — производство/расход еды и воды + рост культур, M33-UI-06, беременности и очередь лечения, M36-UI-02; `L`/`P` показывают `sc_murders` и `sc_milk/sc_eggs`, M34-UI-07); курсор фоном в C++ (дробная сетка, `advance ≈ 9.03`), зум Ctrl/Shift+колесо, панорама MMB/RMB; `Shift+L` — load; `ConcreteSimApi` есть, UI читает demo `get_status` |

## Известные ограничения

1. **Modding** готов: Lua 5.4 sandbox, JSON-манифесты/зависимости, staging-загрузка; merge модов поверх базовой базы (`load_with_base`).
2. **ML-клиент** готов, но не подключён к UI-настройкам; command router —
   library-only. Диалоги жителей в витрине идут через чистую
   `dialogue_fallback` (M35-INT-01): `MlClient` не создаётся,
   HTTP-диалоги не включаются.
3. **Контент skills**: 40 дефов (все 38 из SPEC + 2 legacy); остальные — следующей content-задачей.
4. **Контрактные методы-заглушки**: `Machine::pending_inputs/consume`,
   `Market::update_daily`, `SignalNetwork`/`PowerGrid` вынесены в субмодули,
   `BeltSegment::update` остался no-op; подсистемы используют свои функции.
5. **Save-формат**: WorldSerializer + sidecar витрины **v13** (v4: позиции,
   Body/Health с ранами/условиями/целостностью тканей, `sc_*`, еда/вода,
   `trade_days`, камень/дерево; v5: pending-петиция, `event_log`, могилы;
   v6: браки и дети индексами жителей + `age_days`; v7: ключи грядок;
   v8: ключ+flags+`planted_tick`+`growth`; v9: рёбра отношений с индексами/
   `opinion`/`flags` (cap 200000), `days_married`/`married_tick`/`expectant`/
   `pregnancy_days`, фокус и 38 xp-треков детей + флаги смерти родителей;
   v10: домашние животные с id/видом/ролью/долями/флагами tame+guarding и
   позицией, места культуры с kind/quality/upkeep/active/pos; id мест не
   пишутся — `add_venue()` выдаёт их по порядку файла; v11: до 2048 последних
   judged-дел — type/verdict/damage/tick/индексы участников/свидетели/улики —
   и `prison_until_` по жителям; v12: память отношений — a/b индексы,
   weight/tick/event, cap 100000, сортировка, применяется последней; v13:
   кулдаун разведения — u32 count × {u32 id, f32 breed_cooldown_days}, cap
   512, id из v10-блока, 0..10000, применяется после стада до `tick_day`).
   **Не сохраняются**: память о **мёртвых и изгнанных** жителях (v12 пишет
   только живых), adult-флаг ребёнка (выводится из возраста), цели
   (`milestones`), погода, приёмы пищи, **дикая** фауна (домашние звери —
   в v10), неразобранные justice-дела и очередь лечения
   (`sc_treatment_queue` живёт только в сессии), power/mining/belts
   (пересоздаются), история/караваны (пересоздание от seed).
   v1–v12 читаются (у v12 нет блока кулдауна — cooldown=0; у v11 памяти
   отношений нет — граф без воспоминаний; у v1–v9 животные/культура
   пересоздаются, у v1–v8 отношения пустые);
   обрезанный/битый sidecar, дубликаты ключей грядок, несогласованные блоки
   v6/v9, мусор в v10 (count > 512, kind/role/flags/доли, позиции вне мира,
   дубли id животных), мусор в v11 (type/verdict/индексы/лимиты/damage,
   count > 2048, размер блока тюрьмы ≠ населению), мусор в v12 (weight=0,
   event вне диапазона, пустые индексы, повтор `(a, b)`, count > 100000) и
   мусор в v13 (count > 512, id вне v10-блока, повтор id, кулдаун вне
   0..10000/NaN) отклоняются.
   Отношения на save перебираются O(n²) при 1000 жителях; sidecar v9 — около
   **158 КБ** на 74 ребра / 10 браков / 3 детей; пробный v10 — 15 животных
   (6 домашних) и 3 места культуры, save/load совпадает; проба v11 —
   `cases=909/verdicts=909` до и после load, заключённые совпадают;
   проба v12 — `mem=6`/`edges=78`/`fam=5`/`preg=1` до и после load, два save
   байт-в-байт, v11-файл читается с `mem=0`; проба v13 (M37-SAVE-09) —
   `animals=61`/`tamed=50`/`births=46` до и после load, два save байт-в-байт,
   v12-файл читается с `cooldown=0`; round-trip рёбер после M37-FIX-03 —
   272→272 (было 23).
6. **UI**: DF-экран читает demo `get_status`, а не `ui_bridge::ConcreteSimApi`;
   отдельные экраны легенд/sagas/memorial отсутствуют (только лог/статус).
7. **История-lite** вызывается в витрине (карта 256×256, 30 лет), но глобальная
   симуляция фракций на карте — всё ещё заготовка (Report в TopBar — срез).
8. **Аудио-громкость не персистится**: уровень −28 dB и mute живут только в
   сессии. ObjectDB leak (`instance was leaked`) устранён: stop + 60 мс +
   `stream=null` + `free`.
9. **Ld warnings**: duplicate static libs из-за циклов «модуль ↔ субмодуль»;
   не ошибки, но стоит почистить.
10. **Perf-бюджеты Debug**: часть бюджетов ослаблена под `-O0`/ASan; реальные
    цифры проверяются в Release-сборке, `medical_perf`/`data_loader` —
    CPU-время/best-of-3.
11. **Library-only после merge-wave**: justice (`report_assault`/`auto_trial`;
    `report_murder` заводится в витрине с M34-INT-01, но наказание к внешнему
    нападавшему не применяется), очередь лечения по триажу, события DiseaseOutbreak/CropBlight, schedule,
    food-системы (кроме витринного кормления/скота и грядок), items,
    zones/резервы склада, AI actions/skills gain/colony events, data hot
    reload/tag index, combat melee/tactics, economy
    elasticity/graph/diplomacy/price history, world chunk residency/pressure/
    radiation/fire wind/gas vent, worldgen ruins templates/history names/
    legends sagas, ML — собираются и покрыты тестами, но к главному циклу
    не подключены. Животные (M32-INT-03) и культура **уже выведены** в main
    и панели `P`/`I`.
12. **Дублирование типов**: `DeathCause` есть в `body` и `medical`, `GraveCause`
    отдельно в memorial; контрактных `HistoryResult`/`Intent` нет — до задачи
    архитектора. `medical::DeathCause` — только внутри зоны медицины.
13. **Погода в витрине**: автомат тикает и отдаётся в статус/`TopBar`; влияние
    на культуры подключено (`soil_moisture`, `crop_growth_multiplier`), но
    огонь/газ/температура/жители по-прежнему не зависят от погоды
    (world-модули library-only).
14. **Торговля автоматическая**: караваны и контракты тикают сами, панель `T`
    только показывает состояние; UI-решений (принять/отклонить сделку) нет.
15. **`Trade::events_`** не ограничен по размеру — вызывающий должен периодически
    очищать (follow-up задача).
16. **Лента: один приёмник** (плавильня), маршруты `Route` в витрине не
    используются; front-only маршрут с неподходящим фильтром даёт пробку.
17. **Mining и энергия**: буровая/насос питаются флагом `set_powered`, их ~500 Вт
    не входят в `sc_power_demand`.
18. **Battery bank** схемой machine не выражается (нет `power_storage_j`/
    `charge_rate_w`) — батарея витрины заведена кодом.
19. **Лимит назначений**: `designate_rect` обрабатывает 512 тайлов за вызов
    (остаток — повторным прямоугольником), лимит отдаётся в `designation_limit`.
20. **Снос: спецификация из назначения, а не из тайла**: `remove` всегда несёт
    `item_count = 2`, а возврат идёт только при `kTileFlagPlayerBuilt`; снос
    построенной двери/пола (1 камень) вернёт 2. Природные тайлы снимаются
    молча — камень из недр мира не материализуется.
21. **Еда/вода — фиксированный подвоз** (M33-BAL-01): **12 еды/сутки + урожай
    ферм**, **30 воды/сутки**; не зависят от населения (прежний +1/житель убран),
    но и не моделируют производство/склады в мире; миграция гейтится запасами
    (2·pop еды, 1·pop воды) и покрытием производства — при малом населении
    она почти остановлена. На очень длинном горизонте состав рациона не
    моделируется. Проба: без ферм food **600→548** за 36000 тиков; с
    **90 грядками** — **600→1288** (M33-BAL-01).
22. **Фауна** — 3 вида в витрине (deer/boar/wolf); `elk`/`lynx`/`farm_dog` из
    контента не заспавнены. Дикая фауна и домашние животные (M32-INT-03) —
    разные типы: дикая в sidecar не входит (пересоздаётся от seed), домашние
    сохраняются в **v10** (M33-SAVE-06).
23. **`sc_migrants` после load** = `pop − 20` (точный счётчик не в sidecar).
24. **`NeedEffects.work_speed`/`mood_delta`** не подключены к WorkSystem/MoodSystem
    (в витрине работает только флаг `exhausted`).
25. **`item.schema` без лечебного эффекта**: у медицинских предметов эффект
    выражается только тегами — нужен контракт/расширение схемы.
26. **Витрина под новый мир** (256×256×192, surface 160) пересобрана, но часть
    маркеров/точек по-прежнему ставится эвристиками — при смене site-gen их
    позиции нужно проверять глазами.
27. **Цены вариантов стройки в UI не показаны полностью**: `sc_build_cost = 2`
    относится к стене; дверь/пол/лестница (1 камень) видны только в подсказке.
28. **Лимит параллелизма** батча 42 → 18 (далее 18 → 12 → 6): пик 30/42 давал
    CMake-гонки и load average > 30.
29. **Не прогонялось**: 1000 жителей в самой витрине и полный 30-летний цикл
    истории в связке с колонией; 1000 Body + 4000 рёбер проверены бенчем
    (p95 0.524–0.529 мс Debug), остальное — по бенчам модулей.
30. **Семьи в v9, память отношений в v12**: отношения,
    `days_married`/`married_tick`, беременность
    (`expectant`/`pregnancy_days`), фокус и 38 xp-треков детей, флаги смерти
    родителей сохраняются; adult не пишется отдельным байтом — выводится из
    возраста при load. Память соцсобытий (`RelationMemory`) пишется в **v12**
    (M36-SAVE-08): после load рёбра и история мнений на месте, но только для
    живых жителей — записи о мёртвых/изгнанных теряются (v1–v11 дают пустую
    память).
31. **`sc_births` после load** = число известных детей (счётчик родов не
    сериализуется), поэтому «всего рождений за сессию» теряется.
32. **Цели (M25) не в sidecar**: после `load()` список создаётся заново по
    загруженному состоянию, уже достигнутое может «потеряться», если условие
    перестало выполняться (например, камень потратили).
33. **v6-брак с умершим** восстанавливается как обычный: `dead` не участвует
    в валидации, поэтому вдова/вдовец может снова оказаться в браке после load.
34. **`setup_work()` в `load()`** пересоздаёт доску работ: сохранённые
    назначения теряются, остаются только 24 стартовых dig-задания витрины.
35. **Грядки в v8, старые сейвы — без культур**: v7 хранит ключи `farms_`,
    v8 — состояние `crops_`; файлы v1–v6 после load теряют разметку, а
    недостающие в v8 грядки досаживаются вслепую (стадия роста сбрасывается).
36. **Урожай плоский по видам**: параметры культур (`growth_per_day`,
    `harvest_amount`) в витрине одни для всех — урожай всегда **3 еды**;
    вода/почва берутся из глобальной погоды и не расходуются грядкой,
    вид культуры/семян на рост не влияет.
37. **`farm_key` — 8 бит на ось**: корректно для мира ≤ 255 по каждой оси
    (текущий 256×256×192); при росте мира нужен 3×16-битный ключ или хеш.
38. **Верхний предел еды/воды** — `kFoodCap = 2000`: большой массив грядок
    упирается в потолок, излишек урожая теряется (то же для воды).
39. **M30–M36 в витрине частично**: животные (приручение/охрана/продукция) и
    культура выведены в main и панели `P`/`I` (M32-INT-03, M33-ANIMALS-04,
    M34-INT-01/INT-02), панель `J` показывает оборот еды/воды, рост культур
    (M33-UI-06), беременности и **счётчик** очереди лечения (M36-UI-02;
    сама очередь сидит в модуле и не сохраняется); суточное затухание
    отношений и память ссор включены в главном цикле (M36-INT-01);
    justice `report_assault`/`auto_trial` — модули/тесты (в витрине
    `report_assault` вызывается из бытовых ссор через `step_disputes`);
    `report_murder` вызывается в main (смерть в пределах
    200 тиков после нападения), judged-дела и сроки тюрьмы сохраняются в v11
    (M34-INT-01, M34-SAVE-07); события болезней/порчи — library-only.
    `sc_animals` считает домашних животных, `sc_wild` — дикую фауну.
40. **История цен не в UI**: 30-дневная история/тренд/объём есть в экономике,
    но панель `T` показывает только караваны/контракты/дни.
41. **Пример мода не автозагружается**: `mods/example_crops` (item+recipe+Lua
    `on_load`/`on_tick`, hot reload) проверен тестами, но витрина его не
    подключает — hot reload в демо не показан.
42. **Навык врача в очереди лечения — постоянный 0.6**: у `Resident` нет
    `SkillSystem`, поэтому триаж/скорость лечения не зависят от реального
    навыка; значение — константа витрины (M30).
43. **Правосудие в sidecar — только judged-дела**: v11 восстанавливает до
    2048 последних разобранных дел (приговоры не переигрываются:
    `last_judged_ = case_count()`) и сроки `prison_until_` (M34-SAVE-07);
    неразобранные дела и очередь лечения после `load()` по-прежнему
    теряются (`sc_treatment_queue` — счётчик сессии, панель `J`, M36-UI-02);
    Животные и культура **уже в v10** (M33-SAVE-06); для v1–v9 они
    пересоздаются детерминированно. Изгнанный житель удаляется из всех
    массивов, но justice-дела на него остаются в истории. Внешние участники
    после load получают синтетический id: обвиняемый `0x60000000 + №`,
    жертва `0x61000000 + №` (M37-FIX-02; раньше жертва получала `kNoEntity`,
    и дело отвергалось/терялось) — личность волка/рейдера не восстановить.
    Успешно восстановленные дела — до 2048 последних (более старые обрезаются).
44. **Murder и продукция животных в витрине (M34-INT-01/INT-02)**:
    `report_murder` вызывается из `main.cpp`: смерть жителя не позже
    `kMurderWindowTicks = 200` после укуса волка (`0x40000000+`) или удара
    рейдера (`0x50000000+`) заводит дело Murder (`damage = 1.0`, свидетели —
    до трёх ближайших живых), `++sc_murders`; трибунал судит его как обычно
    (Acquit/Exile), но наказание к внешнему нападавшему не применяется.
    `tick_day` начисляет молоко/яйца в общий склад и `sc_milk/sc_eggs`, а
    `breed()` вызывается раз в 3 игровых суток для пар коз/кур (приручены,
    `hunger01 < 0.5`, `health01 > 0.5`; `sc_animal_births`, потомки
    `0x71000000+`, `tameness 0.2`), собаки не разводятся; потолок —
    `AnimalParams::max_animals` = 500. Проба 30 дней: domestic **6→18**,
    tamed **6→14**, births **0→12**, milk/eggs **114/114**; save/load
    сохраняет **18/14/12**, после load ещё 30 дней births **12→32** без
    коллизий id.
45. **Сохранение отношений — O(n²)** при 1000 жителях (перебор пар на save);
    adult-флаг ребёнка не сериализуется, а выводится из возраста при load
    (M33-FAM-05).
46. **v12–v13 не хранят неразобранные дела и память мёртвых**: в файл идут
    только judged-дела (последние 2048; более старые обрезаются), поэтому
    дело, заведённое после последнего трибунала, после load исчезает.
    Память отношений (`RelationMemory`) пишется в **v12** (M36-SAVE-08), но
    только для живых жителей: записи о мёртвых/изгнанных не сохраняются, а
    файлы v1–v11 восстанавливают граф с пустой памятью.
47. **Статистика M34 — сессионная**: `sc_milk/sc_eggs/sc_murders` в sidecar не
    пишутся, после `load()` начинаются с нуля. История Murder-дел при этом
    восстанавливается в v11, но `sc_murders` по делам **не пересчитывается**
    (счётчик показывает только дела текущей сессии). `sc_animal_births`
    после load поднимается по старшему id приплода, поэтому «всего рождений»
    теряется, как и `sc_births` (п. 31).
48. **v10 хранит не больше 512 домашних животных** (`kDemoStateMaxFauna` =
    512, было 64): cap поднят под `AnimalParams::max_animals = 500`, поэтому
    приплод больше не теряется при save/load; записи идут по возрастанию id,
    а в v13 кулдаун разведения привязан к тем же id (id обязан найтись в
    v10-блоке, иначе sidecar отвергается).
49. **Диалоги M35 — только локальный fallback**: `get_dialogue()` не создаёт
    `MlClient` и не трогает `base_url` — HTTP-диалоги выключены, сети нет.
    Тон реплики выводится только из Mood (`cheerful`/`neutral`/`grim`/
    `stressed`): контекст «рейд»/«голод»/«обычный день» меняет текст, но не
    тон, поэтому при рейде настроение колонии в реплике не отражается.
50. **`get_dialogue()` вне sidecar**: `dialogue_index_`, последняя реплика и
    позиция обхода не сохраняются — после `load()` обход начинается с
    нулевого индекса, а тексты заново выводятся из живого состояния жителей.
51. **M36 в витрине/сейве**: память отношений сохраняется (v12) только для
    **живых** жителей — история мёртвых/изгнанных теряется; очередь лечения и
    неразобранные justice-дела в sidecar не входят (`sc_treatment_queue` —
    счётчик сессии, панель `J`); тон реплик `get_dialogue()` по-прежнему
    выводится только из Mood (M35, п. 49).
52. **M37 в витрине/сейве**:
    - **Мёртвые занимают слот `residents_`**: `living_count()` убирает их из
      населения, целей 10/50/100/500, `sc_population`, резервов миграции и
      colony-лога, но сами векторы `residents_`/`resident_vitals_` не
      сжимаются (индексы воркеров и save не сдвигаются), а cap
      (`kPopulationCap - residents_.size()`) считает мёртвых — они уменьшают
      запас до 1000, пока не удалены.
    - **Двери блокируют движение, не LOS**: `kTileTypeDoor` и
      `kTileTypeWall` непроходимы для рейдеров и жителей (у двери нет
      открытого состояния), но линию удара `raid_line_blocked` (Bresenham)
      блокирует только `kTileTypeWall`; пол/дверь/лестница/вода — нет.
    - **Save v13**: кулдаун разведения животных дописан после v12; v1–v12
      читаются с `cooldown=0`. Judged-дела — по-прежнему **cap 2048** (старые
      обрезаются), неразобранные дела и очередь лечения не сохраняются.
    - Вода в витрине = **30 + 20·`sc_water_`** (насос `W`); `sc_water_` — число
      водных тайлов, восстанавливается из v4, поэтому после load приток воды
      тот же. Проба 100k/366: `water_gain=110`, `pop=126`, `starving=0`.
    - Соцжизнь (M37-INT-01) — 32 пары/сутки, окно 14 суток; ссоры −10/−6
      (не −100), изгнание чистит граф/память/кулдаун/диалог, `Fine` — только
      жителю, обвиняемый не свидетель; рёбра в v9 пишутся все (272→272).
53. **M38 в витрине**: рейдеры ходят по локальному обходу (M39-RAID-01:
    кардинальные шаги, строгое уменьшение Чебышёва, равнодистанционный обход
    без роста дистанции), но **без A***: на сложной геометрии 2 рейдера всё
    ещё могут застрять, а LOS удара по-прежнему блокирует только стена
    (Bresenham). `toggle_raid()` **лечит выживших**:
    `raider_health_` пересоздаётся под `raiders_.size()` со стартовым **1.0**,
    т.е. повторный `R` даёт всем рейдерам полное здоровье. Счётчики
    `sc_caravans/sc_trade_food/sc_trade_stone/sc_raiders_killed` —
    сессионные: в sidecar **v13** не пишутся и после `load()` начинаются с
    нуля.
54. **Выплаты караванов и save v13**: `trade_event_cursor_` ставится на конец
    `events()` в `setup_trade()` и после каждой обработки, поэтому `load()`
    **не повторяет** `Arrived/Robbed` (двойных начислений нет). Событие
    `Robbed` на обычных seed **редко** — ограбление проверено отдельным сидом.
    `Trade::events_` по-прежнему не ограничен по размеру (п. 15): курсор
    защищает от повторных выплат, но не от роста вектора.
55. **M39 — локальный обход, не pathfinding**: `step_raiders` смотрит только
    на 4 кардинальных соседа и не строит маршрут (A* нет), поэтому на сложной
    геометрии (узкие проходы, «ловушки» из нескольких валунов) **2 рейдера
    всё ещё могут застрять**; равнодистанционный обход разрешён только пока
    дистанция Чебышёва не растёт. LOS удара не менялся — по-прежнему
    `raid_line_blocked` (Bresenham, блокирует только стена). Проба
    `seed 20261213`, `toggle_raid`, **12000 тиков**: `killed=6`, `wounded=5`,
    `deaths=2`, `wall_raiders=0`.

## Следующие шаги

1. **Save v14+**: неразобранные justice-дела и очередь лечения, ускорение
   сохранения отношений при 1000 жителях (сейчас O(n²)), погода, громкость
   аудио; adult-флаг оставить производным от возраста (M33-FAM-05) или
   добавить явный байт по решению архитектора; перевести UI на
   `ui_bridge::ConcreteSimApi`.
   Животные/культура — в v10 (M33-SAVE-06), judged-дела и сроки тюрьмы — в
   **v11** (M34-SAVE-07), память отношений — в **v12** (M36-SAVE-08),
   кулдаун разведения и cap стада 512 — в **v13** (M37-SAVE-09).
2. **M34 закрыт: убийства и продукция в витрине** — `report_murder` в main
   (смерть в пределах 200 тиков после нападения), молоко/яйца из
   `AnimalDayResult` в еду и контролируемый `breed` с лимитом стада
   (M34-INT-01/INT-02), judged-дела в v11 (M34-SAVE-07).
   **M35 закрыт: диалоги NPC** — `get_dialogue()` с локальным
   `dialogue_fallback` (M35-INT-01) и панель `Q` (M35-UI-01).
   **M36 закрыт: социальное затухание и память отношений** — суточный
   `decay(1, 0)` + `tick_decay(..., 7*1200)`, Fight-память ссор (70/40) и
   мнение **−10/−6** напрямую (M37-FIX-02; `apply_social_event(Fight)` давал
   −25·intensity с зажимом −100), фикс «обвиняемый в свидетелях»
   (M36-INT-01); панель `J` показывает беременности и очередь лечения
   (M36-UI-02); sidecar **v12** — память отношений (M36-SAVE-08).
   **M37 закрыт: соцжизнь, честное население/вода/стены, save v13** —
   ежедневные Talk-пары после миграций (M37-INT-01), `living_count()` и вода
   30 + 20·насосы, рейдеры не бьют через стену (M37-FIX-01), ссоры −10/−6,
   чистка графа при изгнании, внешняя жертва в v11 (M37-FIX-02), save v13 и
   cap стада 512 (M37-SAVE-09), все рёбра в v9 (M37-FIX-03).
   **M38 закрыт: караваны кормят колонию, жители дают сдачи** —
   `Arrived`/`Robbed` меняют еду/камень через курсор событий
   (M38-TRADE-01), панель `T` показывает поставки (M38-UI-03), у рейдеров
   есть здоровье, житель в `dist <= 1` бьёт 0.15/тик, трофеи +5/+5
   (M38-COMBAT-01).
   **M39 закрыт: рейды обходят препятствия** — `step_raiders` идёт к
   ближайшему живому жителю в радиусе 12 (иначе к центру), отбрасывает
   wall/door/край, пробует 4 кардинальных соседа со строгим уменьшением
   Чебышёва, иначе равнодистанционный обход с детерминированным tie-break
   (M39-RAID-01); проба `seed 20261213`, 12000 тиков — `killed=6`,
   `wounded=5`, `deaths=2`, `wall_raiders=0`. Дальше по рейдам — настоящий
   pathfinding (A*) и лечение выживших в `toggle_raid()`.
   Следующее — вывести остаток M30 в панели:
   justice `report_assault`/`auto_trial`, сама очередь лечения по триажу,
   события DiseaseOutbreak/CropBlight, 30-дневная история цен; животные и
   культура уже в панелях `P`/`I` (с молоком/яйцами, M34-UI-07), `L`
   показывает `sc_murders`, `J` — оборот еды/воды, рост культур
   (M33-UI-06), беременности и счётчик лечения (M36-UI-02).
3. **Масштабы**: 1000 жителей в самой витрине, полный 30-летний цикл истории
   в связке с колонией, бенч `bench_1000`; добить оставшиеся library-only
   зоны (schedule/items/zones/world-подсистемы) и UI-решения по торговле.
4. **Культуры**: разные виды/параметры (пшеница/овощи/семена), расход воды
   грядкой, влияние почвы и мороза в витрине; снять потолок еды 2000 или
   показывать переполнение.
5. **Modding**: hot reload в демо на `mods/example_crops`; ML:
   `MlClient`/HTTP-диалоги поверх локального fallback (M35) и command router
   в UI.
6. **Save/Content**: подключить entities/sim/industry к
   `Archive`/`FrozenSnapshot`; 38 навыков, рецепты/существа/синдромы,
   локализация болезней/порчи.
