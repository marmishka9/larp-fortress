// «Глубина» — GDExtension-мост первого играбельного ASCII-экрана (M8-UI-01).
//
// Зона файла: integrator (AGENTS.md §2). Здесь живёт точка сборки расширения:
// демо-мир-витрина 128x128x96 (World + SiteGenerator + RuinsGenerator), часы
// 20 Гц, 20 жителей, 8 рейдеров, слой визуальных маркеров (машины, руда, вода,
// руины, угрозы) и мост для GDScript (docs/ARCHITECTURE.md §12). Рендер не
// дублируется: кадр собирает CPU-половина `render_glyph` (src/render/glyph),
// класс лишь отдаёт строку в Godot, принимает команды и хранит состояние
// симуляции. GDScript состояние не хранит — только кэш для отображения
// (docs/ARCHITECTURE.md §12).
//
// M11-INT-01: витрина связывает три готовые зоны, не меняя их контракты:
//   * entities/body + entities/medical — у каждого жителя своё Body/Health;
//     рейд наносит простые раны, медицинский проход лечит, смерти считаются.
//     Кровь — собственный advance_blood_loss=false у MedicalSystem (владелец
//     Health::blood — body::HealthSystem), поэтому двойного списания нет;
//   * worldgen/global + worldgen/history — при старте строится глобальная
//     карта 128x128 и по ней история-lite (30 лет); результат лежит в полях
//     класса, уже размеченная карта не перегенерируется;
//   * economy/trade — TradeSystem с сидом, 1–2 каравана и контракт на старте;
//     advance_day вызывается ровно при смене игровых суток (1200 тиков).
// Новые поля не входят в sidecar: load() сбрасывает их явно (см.
// reset_extra_systems) и не ломает прежний формат мира/состояния.
//
// M11-INT-03: power/mining/belts перестали быть заглушками. setup_industry()
// пересоздаёт все три системы от текущего мира (rebuild_world и load):
//   * энергосеть — генератор 5000 Вт и батарея 2 МДж в power_registry_
//     (компоненты PowerNode, топология по радиусу 6 тайлов) плюс три станка-
//     потребителя с компонентом Machine (power_draw_w 200..600 Вт);
//   * добыча — две буровые на рудных тайлах и насос на водном, питание
//     выставлено вручную (PowerSystem станки mining не знает);
//   * конвейер — один сегмент 16 тайлов вдоль ряда '=' витрины.
// Каждые kIndustryFeedTicks тиков готовый выход буровых уезжает на ленту:
// сначала проверяется свободный входной слот, и только потом предмет снимается
// из машины — заполненная лента добычу не теряет.
//
// M11-INT-04: у ленты появился приёмник — плавильня в конце сегмента
// (segment.start + length). Каждый тик после belts_->tick() с конца ленты
// снимается один стек: руда идёт в sc_stock_ore_, не-руда — в брак
// (sc_smelt_waste_). Раз в 20 тиков, пока есть руда, плавится 1 слиток
// (sc_stock_bars_/sc_bars_smelted_); раз в 200 тиков в лог пишется строка
// `[neon-depths] production: ...`. Sidecar поднят до v2: здоровье/раны жителей
// и sc_* счётчики сохраняются, история и караваны пересоздаются от seed (у их
// систем нет публичного serialize), формат мира не менялся. v1 читается.
//
// M31-INT-01: фермы перестали быть плоским «+2 еды за грядку в сутки». У
// каждой грядки своё CropState (src/sim/food/crop.hpp): дневной шаг роста берёт
// влажность почвы и множитель роста у WeatherSystem (src/world/weather), зрелая
// культура собирается (harvest_amount → sc_food_stock_) и сразу пересаживается,
// погибшая от засухи/мороза пересаживается на следующий день. Состояние грядок
// входит в sidecar v8, файлы v1–v7 читаются (грядки досаживаются при load).
//
// M32-SAVE-05: sidecar v9 расширяет семьи. Рёбра графа отношений пишутся
// индексами жителей (opinion и flags, пустые рёбра не сохраняются), браки —
// днями супружества, тиком заключения и беременностью (носитель + дни), дети —
// фокусным навыком, всеми 38 треками опыта и флагами смерти родителей. При
// load v9 записи восстанавливаются через restore_marriage()/restore_child(),
// а не через add_*; файлы v1–v8 читаются прежними ветками, и после них
// отношения пустые (seed_relations() из setup_family() отбрасывается: в файле
// их нет). sc_relationship_edges/sc_pregnancies отдают размер графа и число
// беременных пар в get_status.
//
// M11-INT-05: в витрине появилась дикая фауна — 4 оленя, 2 кабана и 3 волка
// на проходимых тайлах поверхности (детерминированно от seed). Травоядные
// блуждают и убегают от волка/жителя в радиусе 5, волки идут к ближайшему
// живому жителю в радиусе 12 и на дистанции <= 1 кусают через
// health_system_.apply_damage (WoundType::Bite, cooldown 100 тиков), поэтому
// укусы видны в sc_wounded/sc_animal_attacks и лечатся медиком. Животные не
// входят в sidecar: после load они пересоздаются от seed (формат не менялся).
//
// M32-INT-03: к дикой фауне добавились домашние животные и культура.
//   * setup_tamed_animals() ставит рядом с resident[0] 2 козы, 2 курицы и
//     2 собаки (AnimalSystem, id из диапазона 0x70000000; tame = false,
//     tameness01 = 0.1). Раз в игровые сутки tick_tamed_animals() двигает
//     голод (tick_day) и кормит голодного зверя (hunger01 > 0.5) половиной
//     порции из общего запаса еды — не больше одной единицы на животное в
//     день; кормление растит tameness и в итоге ставит tame. sc_tamed_
//     пересчитывается по флагу tame.
//   * step_tamed_guards() раз в 100 тиков ищет собакам-охранникам
//     (role Guard, tame, guarding) волка/рейдера через
//     AnimalSystem::guard_alert. Найденный хищник пишется в event_log
//     («собака облаяла волка»), а жители в 6 тайлах получают +10 к
//     безопасности (satisfy_need Safety) — простой эффект охраны.
//   * setup_culture() создаёт храм, таверну и искусство (quality 0.8–0.9) на
//     проходимых тайлах у центра. Раз в сутки tick_culture() применяет
//     daily_bonus к Mood::mood (clamp -100..100) и Needs::social всех живых
//     и пробует maybe_festival (Rng culture_rng_); праздник пишется в
//     event_log и считается в sc_festivals.
//   * В sidecar v9 ни AnimalSystem, ни CultureSystem не входили: после load()
//     оба состояния сбрасывались и пересоздавались детерминированно от мира и
//     resident[0] (с версии v10 они сохраняются, см. ниже). WildAnimal (дикая
//     фауна) и домашние Animal — разные типы: витрина рисует и тех, и других,
//     но системы у них независимые.
//
// M33-SAVE-06: sidecar v10 сохраняет домашних животных и места культуры.
//   * Блок животных: u32 count + count × {u32 raw id, u8 kind, u8 role,
//     f32 health01, f32 hunger01, f32 tameness01, u8 flags (1 tame, 2 guarding),
//     Vec3i pos}. Записи сортируются по сырому id, поэтому файл байт-
//     детерминирован.
//   * Блок культуры: u32 count + count × {u8 kind, f32 quality01, f32 upkeep,
//     u8 active, Vec3i pos}, отсортированный по (kind, pos). id мест не
//     пишутся: при load add_venue() выдаёт их по порядку файла, и active=false
//     применяется к выданному id, а не к индексу вектора.
//   * При load v10 блоки читаются после v9 и применяются поверх
//     setup_tamed_animals()/setup_culture(): AnimalSystem::clear() сохраняет
//     параметры, поэтому животные восстанавливаются с теми же id/видом/ролью/
//     долями/флагами. Проверки на мусор: count <= 64, kind/role < Count
//     (у AnimalRole Count нет — граница Wild+1), доли 0..1, flags <= 3, kind
//     места < VenueKind::Count, quality01 0..1, upkeep >= 0, active 0/1, все
//     позиции внутри мира. sc_animals_/sc_tamed_ и sc_culture_bonus_ — кеши:
//     они пересчитываются от восстановленного состояния (bonus — чистая
//     функция мест и населения), а не пишутся в файл.
//   * Файлы v1–v9 читаются прежними ветками: животные и культура в них
//     отсутствуют и пересоздаются детерминированно, формат не ломается.
//
// M34-INT-01: продукция домашних животных и дела об убийстве.
//   * tick_tamed_animals() забирает AnimalDayResult у AnimalSystem::tick_day:
//     молоко коз и яйца кур добавляются к sc_food_stock_ (clamp kFoodCap) и
//     копится в sc_milk_/sc_eggs_. Голодные (hunger01 >= 0.8) и больные
//     (health01 <= 0.3) звери продукции не дают — это решает модуль animals;
//     строка о прибавке пишется в дневной журнал, только если продукция была.
//   * у каждого жителя есть last_attacker_/last_attack_tick_ (параллельно
//     residents_): укус волка (id 0x40000000+индекс) и удар рейдера
//     (0x50000000+индекс) при applied записывают нападавшего и тик.
//   * смерть жителя не позже kMurderWindowTicks (200) после последнего
//     нападения заводит дело Murder (report_murder, свидетели — до трёх
//     ближайших живых), ++sc_murders_. Дело судит обычный трибунал
//     (Acquit/Exile); наказание к внешнему нападавшему не применяется.
//   * sc_milk_/sc_eggs_/sc_murders_ — статистика сессии: в sidecar v10 их нет,
//     load() сбрасывает счётчики, а животные/культура восстанавливаются как
//     раньше, поэтому формат v10 не меняется.
//
// M34-INT-02: разведение домашних животных.
//   * раз в kAnimalBreedDayInterval игровых суток tick_tamed_animals() (после
//     голода и кормления) пробует по одной паре на вид: Goat и Chicken — скот,
//     Dog не разводится (охрана), Wolf не домашний. Оба родителя должны быть
//     приручены, сыты (hunger01 < 0.5) и здоровы (health01 > 0.5).
//   * потомок создаётся AnimalSystem::breed (это он проверяет кулдаун
//     breed_cooldown_days и потолок AnimalParams::max_animals); id —
//     0x71000000 + sc_animal_births_, tameness01 = 0.2, роль Livestock, позиция
//     родителя a. Счётчик sc_animal_births_ входит в статус и дневной журнал.
//   * потомки — обычные Animal в tamed_animals_, поэтому sidecar v10 сохраняет
//     их без изменения формата, а apply_saved_fauna_culture() восстанавливает
//     (id/вид/роль/доли/флаги/позиция). После load счётчик родов поднимается по
//     старшему id приплода, чтобы новые дети не столкнулись с сохранёнными.
//
// M42-INT-01: выпас скота и содержание культуры.
//   * Перед tick_day tick_tamed_animals() назначает скот пастбище: животное на
//     поверхности, где пол — трава/почва/суглинок/глина/песок, получает
//     graze(id, 0.8); M44-ANIMALS-06: graze только выставляет pasture01, а
//     tick_day того же дня снимает graze_hunger_per_day * 0.8 голода. В витрине
//     ставка санитизируется до hunger_per_day (0.25), поэтому выпас 0.8 снимает
//     0.2 из 0.25, а +0.05/сутки оставляет скот голодным раз в ~10 дней — он
//     ест со склада, приручается и разводится. Вне пастбища pasture01 = 0, иначе прошлый
//     выпас кормил бы животное вечно. Собаки/волки не пасутся (graze → false и
//     едят со склада), скот на камне/песчанике тоже. Сытый после выпаса скот
//     (< 0.5 после tick_day) еду не расходует. Каждый успешный выпас —
//     ++sc_grazed_ (животное × сутки).
//   * setup_culture() задаёт местам дневное содержание (храм 2, таверна 3,
//     искусство 1), поэтому daily_upkeep() ненулевой; в sidecar v10 upkeep мест
//     и раньше писался, теперь он реально расходуется. Раз в сутки (после
//     кормления жителей, см. advance_clock) pay_culture_upkeep() списывает
//     содержание только из излишка еды над резервом (living * 2), камень не
//     тратится; если излишка не хватило — одно место закрывается
//     (set_active(false)), неоплаченный остаток переносится долгом, в журнал
//     идёт строка о долге. Закрытие
//     обратимо: когда содержание активных мест оплачено и излишка хватает на
//     следующее закрытое место, оно возвращается в строй (set_active(true)).
//     sc_culture_upkeep_ — фактически оплаченное содержание (только еда).
//   * D-013/M47-MAIN-BALANCE: камень на содержание не тратится, закрытие
//     таверна → храм → искусство, открытие искусство → храм → таверна с
//     запасом (1 + cushion) = 2×.
//   * D-020/M47-MAIN-UPKEEP: неоплаченный остаток переносится как долг
//     (sc_culture_upkeep_debt_, гасится со следующим содержанием, в журнал
//     пишется «долг N перенесён»); reopen выбирает последнее закрытое/самое
//     дешёвое место и требует излишек на его стоимость с cushion 2×; потолок
//     содержания места один с CultureSystem — nd::kMaxUpkeep (1e6).
//   * Гейт миграции step_migration() учитывает содержание культуры в food_need
//     и фактическую животную продукцию прошедших суток в food_per_day.
//   * Оба счётчика сессионные: в sidecar v13 их нет (формат не менялся),
//     reset_extra_systems() и load() начинают их с нуля.
//
// M34-SAVE-07: sidecar v11 сохраняет правосудие.
//   * Блок дел: u32 count (<= 2048; если дел больше — пишутся последние) +
//     count × {u8 type, u8 verdict, f32 damage, Tick tick, i32 accused_index,
//     i32 victim_index, u8 witness_count + witness_count × i32, u8
//     evidence_count + evidence_count × u32 DefId}. Индексы — позиции в
//     residents_/worker_ids_, -1 — участник вне колонии (внешний нападавший,
//     умерший или изгнанный житель). Дела идут в порядке регистрации, поэтому
//     файл байт-детерминирован.
//   * При load запись валидируется (type/verdict < Count, индексы в границах
//     или -1, witness_count <= kMaxWitnesses, evidence_count <= kMaxEvidence,
//     damage 0..1) и восстанавливается через JusticeSystem::restore_case();
//     kNoCase — reject всего sidecar. Внешние участники получают синтетический
//     EntityId (0x60000000/0x61000000 + номер дела), свидетели — worker_ids_.
//     После load last_judged_ = sc_verdicts_ = justice_.case_count(): приговоры
//     уже вынесены, повторно трибунал их не судит.
//   * Блок тюрьмы: u32 count == residents_.size() + count × Tick. Размер обязан
//     совпасть с населением, иначе sidecar отвергается. exiled_ не пишется:
//     изгнанные удалены из residents_, а флаги после load ложные.
//   * v1–v10 читаются прежними ветками: дел и сроков в них нет,
//     reset_justice_systems() уже обнулил правосудие.
//
// M36-SAVE-08: sidecar v12 сохраняет память социальных событий графа.
//   * Блок: u32 count + count × {u32 a_index, u32 b_index, i16 weight, Tick
//     tick, u8 event}. a/b — позиции в worker_ids_/residents_ 1:1 (после load
//     сущности создаются заново), event — SocialEvent (0..3), weight 1..100,
//     tick — метка события. Пишутся только воспоминания о других жителях
//     (index_of != -1) с весом 1..100; записи сортируются по (a, b), поэтому
//     файл байт-детерминирован независимо от порядка вытеснения в графе.
//     Потолок — kDemoStateMaxRelationMemories (100000).
//   * При load индексы/вес/событие валидируются (count <= 100000, индексы <
//     населения, a != b, weight 1..100, event < SocialEvent::Count), иначе
//     reject всего sidecar. Память применяется после setup_work()/
//     apply_saved_justice(), когда worker_ids_ готовы: для каждой записи
//     relations_.record_memory(worker_ids_[a], worker_ids_[b], event, tick,
//     weight). sc_relationship_memories_ пересчитывается от графа.
//   * v1–v11 читаются прежними ветками: блока памяти в них нет, после load
//     воспоминаний пусто, а рёбра/семьи/животные/дела восстанавливаются как
//     раньше.
//   * M37-SAVE-09: повтор (a, b) в v12-блоке — reject всего sidecar.
//     record_memory обновил бы одну запись, и счётчик памяти разошёлся бы с
//     файлом.
//
// M37-SAVE-09: sidecar v13 сохраняет кулдаун разведения.
//   * Блок: u32 count + count × {u32 id, f32 breed_cooldown_days}. Записи идут
//     ровно за животными v10-блока (тот же порядок возрастания сырого id),
//     поэтому при load id заведомо есть среди loaded_animals_. Кулдаун —
//     0..kDemoStateMaxBreedCooldownDays (10000), спад делает tick_day.
//   * Потолок v10-блока поднят с 64 до 512 (kDemoStateMaxFauna): витрина
//     разводит скот до AnimalParams::max_animals = 500, и при старом потолке
//     приплод сверх 64-го зверя молча терялся при save/load.
//   * При load count <= 512, id обязан быть среди loaded_animals_ (уникальных
//     id v10-блока), повтор id — reject, кулдаун 0..10000 (NaN отсекается тем
//     же сравнением). Кулдаун применяется через tamed_animals_.find(id) после
//     apply_saved_fauna_culture(), до первого tick_day: иначе родители сразу
//     после load развелись бы повторно.
//   * v1–v12 читаются прежними ветками: блока кулдауна в них нет, животные
//     восстанавливаются как раньше (breed_cooldown_days = 0).
//
// M33-BAL-01: у бесплатного «подвоза за жителя» больше нет места.
//   * дневная ветка даёт только фиксированный base + урожай грядок (еда) и
//     фиксированный base (вода): kFoodPerDayBase/kWaterPerDayBase больше не
//     растут на residents_.size(), поэтому еда не появляется «из воздуха»;
//   * sc_food_produced_/sc_food_eaten_/sc_water_produced_/sc_water_drunk_ —
//     статистика сессии: произведено (base+урожай) и потреблено (порции жителей
//     и скота). В sidecar v9 их нет: формат сейва не менялся, после load()
//     счётчики начинаются с нуля;
//   * порция еды/воды по-прежнему списывается ровно один раз (M19-INT-01:
//     житель «ест» 40 тиков, скот кормится раз в сутки); при пустом складе
//     приёма нет, а критический голод пишется в event_log не чаще раза в сутки;
//   * волна мигрантов принимается, только если склад держит 2 еды и 1 воду на
//     жителя и дневное производство покрывает расход выросшей колонии — голодная
//     колония не растёт. Темп волн (600 тиков, 5–10) и cap 1000 не менялись.
//
// M35-INT-01: диалоги жителей в витрине (без сети и ML-клиента).
//   * get_dialogue() идёт по residents_ от dialogue_index_ и берёт первого
//     живого (resident_vitals_[i].dead == false); после выдачи индекс
//     сдвигается на i+1, поэтому подряд идущие вызовы обходят колонию по кругу.
//     Живых нет (пустая колония или все мертвы) — пустой Dictionary.
//   * Вход собирается из состояния жителя: имя «житель N», роль «раненый» при
//     открытой ране (has_open_wound) или «житель колонии», Mood из residents_[i],
//     событие «рейд» при raid_active_, иначе «голод» при Hunger < 60, иначе
//     «обычный день»; created_tick = clock_.tick.
//   * Реплика — чистая dialogue_fallback(input, DialogueLanguage::Ru) из
//     src/ml/dialogue: тот же Mood/контекст всегда дают тот же текст и тон,
//     MlClient/base_url не трогаются. Dictionary: name, text, tone, index.
//
// M37-FIX-01: население, вода и стены честные.
//   * living_count() — число живых (resident_vitals_ без dead) при общем
//     размере min(residents_, resident_vitals_), чтобы расхождение векторов не
//     читалось за границей. Мёртвые остаются в residents_ (индексы воркеров и
//     сейва не сдвигаются), но больше не считаются населением: цели 10/50/100/
//     500, sc_population/population в статусе, волна миграции (future_pop,
//     резервы, расход) и colony-лог берут только живых. Мёртвый житель не
//     закрывает цель и не утяжеляет миграционный гейт.
//   * вода в сутки = kWaterPerDayBase + kWaterPerPumpPerDay * sc_water_
//     (30 + 20 за каждый насос; в витрине до четырёх 'W'). Дневная ветка
//     добавляет water_gain_per_day(), step_migration считает production_ok по
//     нему же — жёсткий гейт «kWaterPerDayBase >= water_need» снят, поэтому
//     рост колонии не встаёт на 31-м жителе.
//   * рейдеры не ходят в стены: шаг по каждой оси проверяет целевой тайл
//     (kTileTypeWall/kTileTypeDoor для движения — блок; двери в витрине
//     проходимыми не считаются, у них нет открытого состояния, и жители
//     (step_residents) в дверь тоже не заходят).
//   * удар рейдера проверяет линию до жителя (Bresenham по тайлам): стена
//     между ними отменяет удар, пол/двери/пустота линию не блокируют.
//
// Класс регистрируется на MODULE_INITIALIZATION_LEVEL_SCENE и обязан печатать
// `NeonDepths ready`: на этой строке держится scripts/check-godot.sh.

#include <gdextension_interface.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/char_string.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/variant/vector3i.hpp>

#include "contracts/combat.hpp"
#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/entities.hpp"
#include "contracts/industry.hpp"
#include "contracts/render.hpp"
#include "contracts/world.hpp"
#include "contracts/worldgen.hpp"
#include "data/loc/locale_table.hpp"
#include "economy/trade/trade.hpp"
#include "entities/body/body_factory.hpp"
#include "entities/body/health_system.hpp"
#include "entities/medical/medical_system.hpp"
#include "entities/medical/treatment_queue.hpp"
#include "industry/belts/belts.hpp"
#include "industry/mining/mining.hpp"
#include "industry/power/power_system.hpp"
#include "ml/dialogue/dialogue_service.hpp"
#include "render/glyph/glyph_renderer.hpp"
#include "save/world/world_serializer.hpp"
#include "sim/animals/animals.hpp"
#include "sim/colony_events/colony_events.hpp"
#include "sim/culture/culture.hpp"
#include "sim/family/family.hpp"
#include "sim/food/crop.hpp"
#include "sim/justice/justice.hpp"
#include "sim/memorial/memorial.hpp"
#include "sim/mood/mood.hpp"
#include "sim/needs/need_effects.hpp"
#include "sim/needs/needs.hpp"
#include "sim/relations/relationship_graph.hpp"
#include "sim/work/construction.hpp"
#include "sim/work/stockpile.hpp"
#include "sim/work/work_system.hpp"
#include "world/fire/fire_system.hpp"
#include "world/weather/weather.hpp"
#include "worldgen/global/world_generator.hpp"
#include "worldgen/history/history.hpp"
#include "worldgen/legends/legends.hpp"
#include "worldgen/ruins/ruins_generator.hpp"
#include "worldgen/site/site_generator.hpp"

namespace nd {

namespace {

// Демо-мир-витрина: 128x128x96 тайлов, поверхность на z = 64. Участок такого
// размера покрывает все слои (трава, почва, песчаник, известняк, гранит, вода,
// руды) и по высоте оставляет место над поверхностью и подземным руинам.
constexpr std::int16_t kWorldSizeX = 256;
constexpr std::int16_t kWorldSizeY = 256;
constexpr std::int16_t kWorldSizeZ = 192;
constexpr std::int16_t kDemoSurfaceZ = 160;
constexpr std::uint64_t kDefaultSeed = 20261213ull;

// Clock 20 Гц (include/contracts/core.hpp): 20 тиков в секунду, 1200 тиков в
// сутках, 28 дней в месяце, 12 месяцев в году. Реальное время считает GDScript
// (godot/ui/main.gd), C++ двигает симуляцию только по вызову tick(n).
constexpr std::uint32_t kTickHz = 20;
constexpr std::uint32_t kTicksPerDay = 1200;
constexpr std::uint32_t kDaysPerMonth = 28;
constexpr std::uint32_t kMonthsPerYear = 12;

constexpr std::size_t kResidentCount = 20;      // 0 — игрок, 1.. — гуляющие жители
constexpr std::int64_t kMaxTicksPerCall = 2000; // защита от зависания GDScript
constexpr int kMaxFrameWidth = 400;             // с запасом от SPEC §17.1 (240)
constexpr int kMaxFrameHeight = 200;            // с запасом от SPEC §17.1 (80)

// M11-INT-01: витринные параметры трёх подключённых зон.
//   * глобальная карта истории — 128x128 клеток (минимальный размер, на
//     котором WorldGenerator даёт все биомы, а HistoryGenerator — 30 лет
//     событий без заметной задержки старта);
//   * рейд: рейдер бьёт ближайшего живого жителя не дальше kRaidReachTiles
//     раз в kRaidStrikeCooldownTicks тиков; урон простой, без боёвки;
//   * медик: раз в kMedicIntervalTicks тиков накладывает бинт на самую
//     кровоточащую рану жителя (MedicalSystem::bandage).
constexpr std::int32_t kHistoryMapSize = 256;
constexpr Tick kRaidStrikeCooldownTicks = 180; // 9 с при 20 Гц
constexpr int kRaidReachTiles = 6;
constexpr float kRaidStrikeEnergyJ = 30.0f;
constexpr float kRaidStrikePenetration = 0.35f;
constexpr Tick kMedicIntervalTicks = 120; // 6 с при 20 Гц
// M38-COMBAT-01: жители дают сдачи. У рейдера 1.0 здоровья; живой житель на
// соседнем тайле (dist <= 1 по Чебышёву) бьёт рейдера на 0.15 за тик, и на
// каждого рейдера приходится не больше одного защитника за тик. Рейдер с
// health <= 0 выпадает из набега и оставляет 5 камня и 5 еды колонии.
constexpr float kRaiderMaxHealth = 1.0f;
constexpr float kRaiderRetaliateDamage = 0.15f;
constexpr int kRaiderRetaliateRangeTiles = 1;
constexpr std::uint32_t kRaiderLootStone = 5;
constexpr std::int64_t kRaiderLootFood = 5;

// M11-INT-03: витрина энергосети, добычи и конвейеров.
//   * сеть: генератор на 5 кВт, батарея 2 МДж (заряд/разряд до 2 кВт, старт
//     наполовину заряженной) и три потребителя на 200..600 Вт в радиусе связи
//     6 тайлов от узлов (kPowerLinkRadiusTiles);
//   * добыча: две буровые на рудных тайлах и насос на водном; запас жилы 200
//     единиц, 2 единицы/с — 100 с работы, чего с запасом хватает headless-
//     прогону;
//   * конвейер: один сегмент 16 тайлов по прямой вдоль ряда '=' витрины;
//   * связь добычи и ленты: раз в 20 тиков (1 с при 20 Гц).
constexpr Tick kIndustryFeedTicks = 20;
constexpr float kShowcaseGeneratorW = 5000.0f;
constexpr float kShowcaseBatteryCapacityJ = 2.0e6f;
constexpr float kShowcaseBatteryChargeW = 2000.0f;
constexpr float kShowcaseBatteryStartJ = 1.0e6f;
constexpr float kShowcaseMiningPowerW = 500.0f;
constexpr float kShowcaseSolidRatePerS = 2.0f;
constexpr float kShowcaseFluidRatePerS = 5.0f;
constexpr std::uint32_t kShowcaseVeinReserve = 200;
constexpr DefId kShowcaseOreItem = 1; // def/mat id витрины: реестр data ещё не грузится
constexpr DefId kShowcaseOreMaterial = 1;
constexpr std::uint8_t kBeltSegmentLength = 16;
constexpr std::size_t kBeltSegmentCapacity = 8; // add_segment один, запас на будущее

// M11-INT-04: приёмник ленты (плавильня) и sidecar.
//   * приёмник стоит на segment.start + length и забирает один стек за тик;
//   * плавка — 1 слиток за 20 тиков (1 с), ровно по одной единице руды;
//   * production-строка в лог — раз в 200 тиков (10 с), не каждый тик;
//   * v2 sidecar добавляет здоровье/раны жителей и sc_* счётчики в конец файла,
//     поэтому v1 читается прежним разбором.
constexpr Tick kSmeltIntervalTicks = 20;
constexpr Tick kProductionLogTicks = 200;
constexpr std::uint32_t kDemoStateVersionVitals = 2;
// M11-INT-07: v3 дописывает в конец файла запасы еды/воды и счётчики
// кормления. v1 и v2 читаются прежними ветками (для них еда/вода — дефолт).
constexpr std::uint32_t kDemoStateVersionFood = 3;
// M16-INT-01: v4 дописывает в конец счётчики склада (камень/дерево).
constexpr std::uint32_t kDemoStateVersionStockpile = 4;
// M21-SAVE-02: v5 дописывает pending-петицию, event_log и могилы.
constexpr std::uint32_t kDemoStateVersionEvents = 5;
// M26-SAVE-03: v6 дописывает браки и детей (индексы жителей).
constexpr std::uint32_t kDemoStateVersionFamily = 6;
// M28-INT-01: v7 дописывает ключи грядок ферм.
constexpr std::uint32_t kDemoStateVersionFarms = 7;
// M31-INT-01: v8 дописывает состояние грядок (ключ, флаги, тик посева, рост).
constexpr std::uint32_t kDemoStateVersionCrops = 8;
// M32-SAVE-05: v9 дописывает рёбра отношений (индексы жителей, opinion,
// flags), состояние браков (дни, тик, беременность) и навыки детей (фокус,
// опыт фокуса, флаги смерти родителей). Блоки идут после v8 и читаются только
// для v9: файлы v1–v8 восстанавливаются прежними ветками (отношения пустые).
constexpr std::uint32_t kDemoStateVersionRelations = 9;
// M33-SAVE-06: v10 дописывает домашних животных (id, вид, роль, доли, флаги
// tame/guarding, позиция) и места культуры (вид, качество, содержание, active,
// позиция). Оба блока идут после v9 и читаются только для v10: файлы v1–v9
// восстанавливают эти системы прежними ветками (setup_tamed_animals/
// setup_culture), поэтому старый сейв читается как раньше.
constexpr std::uint32_t kDemoStateVersionFaunaCulture = 10;
// Потолки блоков: витрина держит 6 домашних зверей и 3 места культуры. 512 —
// предел стада для v10-блока (M37-SAVE-09): AnimalParams::max_animals = 500,
// поэтому весь приплод влезает в файл с запасом, а битый count по-прежнему не
// может съесть память (512 записей — это десятки КБ).
constexpr std::uint32_t kDemoStateMaxFauna = 512;
constexpr std::uint32_t kDemoStateMaxVenues = 64;
// У AnimalRole нет члена Count (Livestock/Guard/Wild): граница ролей — Wild+1.
constexpr std::uint8_t kAnimalRoleCount = static_cast<std::uint8_t>(AnimalRole::Wild) + 1u;
constexpr std::uint32_t kDemoStateMaxRelations = 200000;
// M32-SAVE-05: защита от мусора в треках навыков ребёнка. Реальный опыт
// насыщается на пороге 20 уровня (100 * 20 * 21 / 2 = 21000), так что 10M —
// заведомо завышенный, но безопасный потолок.
constexpr std::uint32_t kDemoStateMaxChildSkillXp = 10000000;
constexpr std::uint32_t kDemoStateMaxFarms = 4096;
constexpr std::uint32_t kDemoStateMaxMarriages = 1024;
constexpr std::uint16_t kDemoStateMaxString = 512;  // имя/строка лога/ключ причины
constexpr std::uint32_t kDemoStateMaxLogLines = 5;  // event_log_ держит 5
constexpr std::uint32_t kDemoStateMaxGraves = 1024; // ёмкость MemorialSystem
constexpr std::uint32_t kDemoStateMaxResidents = 4096;
constexpr std::uint32_t kDemoStateMaxWounds = 4096;
constexpr std::uint32_t kDemoStateMaxConditions = 4096;
constexpr std::uint32_t kDemoStateMaxParts = 1024;
// M34-SAVE-07: v11 дописывает дела правосудия (тип/приговор/участники-индексы/
// свидетели/улики/damage/tick) и сроки тюрьмы (Tick на жителя). Блоки идут
// после v10 и читаются только для v11: файлы v1–v10 восстанавливают правосудие
// прежней веткой (reset_justice_systems() — дел и сроков нет).
constexpr std::uint32_t kDemoStateVersionJustice = 11;
// M36-SAVE-08: v12 дописывает память социальных событий (a/b — индексы
// жителей, weight 1..100, tick, событие). Блок идёт после v11 и читается
// только для v12: файлы v1–v11 восстанавливают граф без воспоминаний.
constexpr std::uint32_t kDemoStateVersionMemories = 12;
// M37-SAVE-09: v13 дописывает кулдаун разведения животных (id + f32
// breed_cooldown_days). Блок идёт после v12 и читается только для v13: файлы
// v1–v12 восстанавливают стадо как раньше (кулдаун 0).
constexpr std::uint32_t kDemoStateVersionAnimalCare = 13;
// M47-LOOP-01 (D-017): v14 дописывает блок петли игрока. Формат (26 байт):
//   u16 goal_mask (биты 0..13), u8 tutorial_mask (биты 0..6),
//   u8 tutorial_enabled (0/1), u8 tutorial_step (0..6, 7 = -1 завершено/
//   выключено), u8 difficulty (0..2), u32 sc_player_digs, u32
//   sc_player_builds, u32 sc_built_tiles, u32 sc_completed_jobs, u32
//   sc_raid_survived. Мусор (старшие биты масок, шаг >7, difficulty >2,
//   счётчик >1e9) — reject всего sidecar. Файлы v1–v13 читаются: блока нет,
//   difficulty = normal, обучение включено, цели/шаги пересчитаны от состояния.
constexpr std::uint32_t kDemoStateVersionM47 = 14;
constexpr std::uint32_t kDemoStateMaxM47Counter = 1000000000u;
// M47-MAIN-BALANCE (D-017): v15 дописывает блок склада еды fresh/stored —
// два i64 (0..kFoodCap, сумма <= kFoodCap). Остаток порчи ведер и EMA
// транзиентны и в файл не пишутся. Файлы v1–v14 читаются: блока нет,
// v3–v14 дают stored = старый sc_food, fresh = 0 (v1–v2 — стартовые запасы).
constexpr std::uint32_t kDemoStateVersionBalance = 15;
// M47-MAIN-FIRE (D-011/D-017): v16 дописывает в конец активные ячейки огня —
// u32 count (<= kDemoStateMaxFireCells) + count × {i16 x, i16 y, i16 z,
// f32 fuel}. Записи сортируются по (z, y, x). Файлы v1–v15 читаются прежними
// ветками: блока нет, активных ячеек 0. Мусор в блоке (count > cap, позиция
// вне мира, NaN/<=0/>1e6 fuel, повтор позиции) — reject всего sidecar.
constexpr std::uint32_t kDemoStateVersionFire = kDemoStateVersionBalance + 1;
// Потолок кулдауна в файле: штатный breed_cooldown_days = 3 дня, 10000 —
// заведомо завышенный, но безопасный предел, отсекающий мусор и NaN.
constexpr float kDemoStateMaxBreedCooldownDays = 10000.0f;
// Потолок памяти в файле: у жителя не больше kMaxMemoriesPerEntity (8)
// записей, 100000 покрывает граф на 1000 жителей с запасом и не даёт битому
// count съесть память.
constexpr std::uint32_t kDemoStateMaxRelationMemories = 100000;
// Потолок дел в файле: журнал за сессию может вырасти, но для расследования
// достаточно 2048 последних дел; излишек обрезается (пишутся последние).
constexpr std::uint32_t kDemoStateMaxJusticeCases = 2048;
// Синтетические id для участников дела, которых больше нет среди жителей (волк,
// рейдер, умерший/изгнанный): 0x60000000 + номер дела для нападавшего и
// 0x61000000 + номер дела для жертвы. Диапазоны не пересекаются с жителями
// (entt), волками (0x40000000), рейдерами (0x50000000) и зверями (0x70000000+
// /0x71000000+), а разные базы держат accused != victim даже у внешних дел.
// M37-FIX-02: victim_index == -1 (жертва вне колонии) больше не превращается в
// kNoEntity — is_valid_crime отверг бы такое дело, и restore_case молча терял
// запись. Синтетическая жертва делает дело валидным, а разные базы гарантируют
// accused != victim и у пары «внешний нападавший + внешняя жертва».
constexpr std::uint32_t kExternalAccusedIdBase = 0x60000000u;
constexpr std::uint32_t kExternalVictimIdBase = 0x61000000u;
// 0xFFFFFFFF (как у браков/детей) — «индекса нет»: участник вне residents_.
constexpr std::int32_t kSavedNoResident = -1;

// M11-INT-05: дикая фауна витрины.
//   * виды: 0 deer, 1 boar, 2 wolf (числа входят в статус);
//   * шаг — раз в kAnimalStepTicks тиков (с детерминированным сдвигом по
//     индексу), волк видит жителя на 12 тайлов, добыча бежит от угрозы на 5;
//   * укус — WoundType::Bite, 25 Дж, penetration 0.3, кулдаун 100 тиков;
//   * животные в sidecar не входят и после load пересоздаются от seed.
constexpr std::uint8_t kSpeciesDeer = 0;
constexpr std::uint8_t kSpeciesBoar = 1;
constexpr std::uint8_t kSpeciesWolf = 2;
constexpr std::size_t kDeerCount = 4;
constexpr std::size_t kBoarCount = 2;
constexpr std::size_t kWolfCount = 3;
constexpr Tick kAnimalStepTicks = 4;
constexpr int kWolfSightTiles = 12;
constexpr int kPreyFleeTiles = 5;
constexpr Tick kAnimalBiteCooldownTicks = 100;
constexpr float kAnimalBiteEnergyJ = 25.0f;
constexpr float kAnimalBitePenetration = 0.3f;

// M32-INT-02: правосудие и очередь лечения витрины.
//   * нападение волка/рейдера создаёт дело Assault не чаще, чем раз в
//     kJusticeAssaultCooldownTicks тиков на одного нападающего (иначе трибунал
//     каждый день разбирал бы десятки однотипных дел);
//   * свидетели — до трёх ближайших живых жителей вокруг жертвы;
//   * срок тюрьмы переводится в тики по 1200 тиков/сутки;
//   * навык врача витрины постоянный 0.6: у Resident нет своего SkillSystem,
//     а Medicine ребёнка/жителя пока не моделируется (см. отчёт).
constexpr Tick kJusticeAssaultCooldownTicks = 100;
constexpr std::size_t kJusticeMaxWitnesses = 3;
// M34-INT-01: смерть жителя в этом окне после последнего нападения (укус волка
// или удар рейдера) считается убийством: 200 тиков = 10 игровых секунд при
// 20 Гц. Более раннее нападение к делу не ведёт — смерть списывается на голод,
// сепсис или другой источник.
constexpr Tick kMurderWindowTicks = 200;
constexpr Tick kPrisonTicksPerDay = kTicksPerDay;
constexpr float kShowcaseDoctorSkill01 = 0.6f;

// M32-INT-03: домашние животные и места культуры витрины.
//   * id домашних зверей — отдельный диапазон 0x70000000, чтобы не пересечься
//     с волками (0x40000000, дела правосудия) и рейдерами (0x50000000);
//   * кормление — раз в игровые сутки: голодному зверю (hunger01 > 0.5)
//     достаётся 0.5 корма из общего запаса еды (не больше 1 единицы в день);
//   * собака-охранник проверяет хищника раз в kGuardAlertTicks тиков;
//     жители в kGuardComfortTiles тайлах получают +10 к безопасности;
//   * качество мест культуры — 0.6..0.9 из задачи (храм 0.9, таверна 0.7,
//     искусство 0.8), позиции ищутся на проходимых тайлах у центра.
constexpr std::uint32_t kTamedAnimalIdBase = 0x70000000u;
constexpr float kTamedStartTameness01 = 0.1f;
constexpr float kAnimalFeedHunger01 = 0.5f;
constexpr float kAnimalFeedAmount = 1.0f;
// M34-INT-02: приплод живёт в отдельном диапазоне id (0x71000000 + число уже
// полученных потомков), чтобы не пересекаться с посевом setup_tamed_animals
// (0x70000000), волками (0x40000000) и рейдерами (0x50000000).
constexpr std::uint32_t kAnimalChildIdBase = 0x71000000u;
// Раз в сколько игровых суток tick_tamed_animals пробует развести пары.
constexpr std::uint32_t kAnimalBreedDayInterval = 3;
// Условия пары сверх проверок AnimalSystem::breed (кулдаун, потолок стада):
// оба родителя сыты и здоровы. Порог тот же, что у задачи: hunger01 < 0.5 и
// health01 > 0.5, то есть строгие неравенства (ровно 0.5 — уже не пара).
constexpr float kAnimalBreedHunger01 = 0.5f;
constexpr float kAnimalBreedHealth01 = 0.5f;
constexpr Tick kGuardAlertTicks = 100;
constexpr int kGuardComfortTiles = 6;
constexpr float kGuardSafetyPoints = 10.0f;
constexpr float kShrineQuality01 = 0.9f;
constexpr float kTavernQuality01 = 0.7f;
constexpr float kArtQuality01 = 0.8f;
constexpr int kShowcaseSpotRadius = 12;

// M42-INT-01: выпас скота и содержание культуры.
//   * скот на поверхности, где пол — рыхлая почва (трава/почва/суглинок/глина/
//     песок), пасётся: graze(id, 0.8) выставляет pasture01, и tick_day снимает
//     graze_hunger_per_day * 0.8 голода (в витрине санитизация до 0.25 даёт
//     0.2 из дневных 0.25); камень/песчаник/дерево — не пастбище (pasture01 =
//     0);
//   * каждое активное место культуры требует содержания в сутки: храм 2,
//     таверна 3, искусство 1 (единицы еды-эквивалента). Списывается из
//     sc_food_stock_, остаток — из камня stockpile_; если не хватило и камня —
//     одно место закрывается (см. tick_culture).
constexpr float kAnimalGrazePasture01 = 0.8f;
constexpr float kShrineUpkeepPerDay = 2.0f;
constexpr float kTavernUpkeepPerDay = 3.0f;
constexpr float kArtUpkeepPerDay = 1.0f;
// M42-INT-01 (ревью) / D-020: потолок содержания одного места — один и тот же
// с nd::kMaxUpkeep (CultureSystem, 1e6), чтобы мод-сейв с upkeep > 1000 не
// терял значение при load и каст в int64 не давал UB.
constexpr float kMaxVenueUpkeepPerDay = kMaxUpkeep;
// Верхняя граница суммарного содержания за сутки (int64-каст в double до
// округления): заведомо больше любого достижимого при потолке на место.
constexpr double kMaxTotalUpkeepUnits = 1.0e7;

// Округление дневного содержания до целых единиц: отрицательные/NaN → 0,
// +inf/огромные значения клампятся до kMaxTotalUpkeepUnits, чтобы каст в
// int64 не был UB.
std::int64_t clamp_upkeep_units(double value) {
  if (!(value > 0.0)) {
    return 0;
  }
  const double capped = value > kMaxTotalUpkeepUnits ? kMaxTotalUpkeepUnits : value;
  return static_cast<std::int64_t>(capped + 0.5);
}

// M40-LABOR-01: труд — дефицитный ресурс. Один фермер ведёт до 6 грядок, один
// пастух — до 8 голов скота, а работать могут только 75% живых жителей
// (дети/раненые/занятые вне витрины считаются недоступными). Пул округляется
// вниз: 20 жителей дают 15 рабочих рук. Фермеры получают приоритет перед
// пастухами, остаток пула идёт на скот.
constexpr std::int64_t kPlotsPerFarmer = 6;
constexpr std::int64_t kAnimalsPerHerder = 8;
constexpr std::int64_t kLaborSharePercent = 75;

// Один дикий зверь витрины: позиция в тайлах, вид, флаг жизни и тик готовности
// укуса. M32-INT-03: тип переименован в WildAnimal, чтобы не путаться с
// домашним nd::Animal из src/sim/animals (у них разные системы и поля).
struct WildAnimal {
  Vec3i pos{};
  std::uint8_t species = kSpeciesDeer;
  bool alive = true;
  Tick cooldown = 0;
};

// M26-SAVE-03: брак/ребёнок из sidecar v6 в виде индексов жителей.
// M32-SAVE-05: v9 дописывает состояние брака (дни/тик/беременность) в том же
// порядке записей, поэтому поля живут в той же структуре.
struct SavedMarriage {
  std::uint32_t a = 0;
  std::uint32_t b = 0;
  std::uint32_t days_married = 0;
  Tick married_tick = 0;
  std::uint32_t expectant = 0xFFFFFFFFu; // 0xFFFFFFFF = беременности нет
  std::uint32_t pregnancy_days = 0;
};

struct SavedChild {
  std::uint32_t child = 0;
  std::uint32_t mother = 0xFFFFFFFFu; // 0xFFFFFFFF = родителя нет
  std::uint32_t father = 0xFFFFFFFFu;
  std::uint32_t age_days = 0;
  // M32-SAVE-05: v9 — фокусный навык (id 1..38), флаги смерти родителей
  // (1 mother_dead, 2 father_dead) и все 38 треков навыков в порядке
  // skill_index (не только фокус: наставники/моды дают опыт другим навыкам).
  std::uint8_t focus = 0;
  std::uint8_t flags = 0;
  std::array<std::uint32_t, kSkillCount> xp{};
};

// M32-SAVE-05: ребро графа отношений из sidecar v9. Индексы — позиции в
// residents_/worker_ids_ (как у браков): после load сущности создаются заново.
struct SavedRelation {
  std::uint32_t a = 0;
  std::uint32_t b = 0;
  std::int16_t opinion = 0;
  std::uint8_t flags = 0;
};

// M33-SAVE-06: домашнее животное из sidecar v10. id — сырой EntityId: витрина
// раздаёт их из фиксированного диапазона 0x70000000 и после load не
// пересоздаёт сущности, поэтому id восстанавливается как есть. flags: 1 — tame,
// 2 — guarding.
struct SavedAnimal {
  std::uint32_t id = 0;
  std::uint8_t kind = 0;
  std::uint8_t role = 0;
  float health01 = 1.0f;
  float hunger01 = 0.0f;
  float tameness01 = 0.0f;
  std::uint8_t flags = 0;
  Vec3i pos{};
};

// M33-SAVE-06: место культуры из sidecar v10. id не пишется: add_venue()
// выдаёт его по порядку файла, active применяется к выданному id.
struct SavedVenue {
  std::uint8_t kind = 0;
  float quality01 = 0.0f;
  float upkeep = 0.0f;
  std::uint8_t active = 1;
  Vec3i pos{};
};

// M34-SAVE-07: дело правосудия из sidecar v11. Участники — индексы в
// residents_/worker_ids_ (после load сущности создаются заново), -1 —
// участника среди жителей нет (внешний нападавший/умерший/изгнанный). Улики —
// DefId предметов. Формат детерминирован: дела идут в порядке регистрации,
// save пишет последние kDemoStateMaxJusticeCases.
struct SavedJusticeCase {
  std::uint8_t type = 0;
  std::uint8_t verdict = 0;
  float damage = 0.0f;
  Tick tick = 0;
  std::int32_t accused_index = kSavedNoResident;
  std::int32_t victim_index = kSavedNoResident;
  std::vector<std::int32_t> witnesses;
  std::vector<DefId> evidence;
};

// M36-SAVE-08: воспоминание о социальном событии из sidecar v12. Индексы
// a/b — позиции в residents_/worker_ids_ (после load сущности создаются
// заново), event — SocialEvent (0..3), weight — 1..100, tick — метка события.
// Формат детерминирован: записи сортируются по (a, b).
struct SavedMemory {
  std::uint32_t a = 0;
  std::uint32_t b = 0;
  std::int16_t weight = 0;
  Tick tick = 0;
  std::uint8_t event = 0;
};

// M37-SAVE-09: кулдаун разведения животного из sidecar v13. id — тот же сырой
// EntityId, что в v10-блоке: пишется только для животного, попавшего в v10, и
// при load обязан найтись среди loaded_animals_.
struct SavedAnimalCare {
  std::uint32_t id = 0;
  float breed_cooldown_days = 0.0f;
};

// M47-MAIN-FIRE: активная ячейка огня из sidecar v16 (позиция + топливо).
struct SavedFireCell {
  std::int16_t x = 0;
  std::int16_t y = 0;
  std::int16_t z = 0;
  float fuel = 0.0f;
};

// M47-LOOP-01: петля игрока — цели 10+4, обучение 7 шагов, сложность и локаль.
// Кнобы §4.1 спеки docs/design/m47-player-loop-goals.md. Порядок целей/шагов
// фиксирован: индекс — ключ goal_keys/tutorial_keys и локального ключа
// goal.<id>.title / tutorial.<id>.title.
constexpr std::size_t kGoalCountCore = 10;
constexpr std::size_t kGoalCountDistant = 4;
constexpr std::size_t kGoalCount = kGoalCountCore + kGoalCountDistant;
constexpr std::size_t kTutorialStepCount = 7;
constexpr Tick kGoalEvalIntervalTicks = 20; // 1 с при 20 Гц

constexpr const char* kGoalKeys[kGoalCount] = {
    "work", "shelter", "farm",   "pop25",    "bars",    "trade",  "families",
    "raid", "pop50",   "pop100", "stone500", "bars500", "pop500", "pop1000",
};
constexpr std::int64_t kGoalTargets[kGoalCount] = {
    25,  // work: sc_completed_jobs
    8,   // shelter: sc_built_tiles
    4,   // farm: sc_farms
    25,  // pop25: sc_population
    10,  // bars: sc_stock_bars
    3,   // trade: trade_days
    3,   // families: sc_families
    1,   // raid: sc_raid_survived
    50,  // pop50: sc_population
    100, // pop100: sc_population
    500, // stone500: sc_stone
    500, // bars500: sc_stock_bars
    500, // pop500: sc_population
    1000 // pop1000: sc_population
};
constexpr const char* kTutorialKeys[kTutorialStepCount] = {
    "dig", "shelter", "farm", "people", "production", "trade", "defense",
};
constexpr std::int64_t kTutorialTargets[kTutorialStepCount] = {
    1,  // dig: sc_player_digs
    5,  // shelter: sc_player_builds
    4,  // farm: sc_farms
    25, // people: sc_population
    5,  // production: sc_stock_bars
    1,  // trade: trade_days
    1,  // defense: sc_raid_survived
};

// M47-LOOP-01: пресеты сложности §4.2/D-008. Меняют только пять стартовых
// значений (еда, вода, камень, дерево, число рейдеров); потребление,
// производство, урон, цены, гейт миграции и волны одинаковы.
struct DifficultyPreset {
  const char* name;
  std::int64_t food;
  std::int64_t water;
  std::uint32_t stone;
  std::uint32_t wood;
  std::size_t raiders;
};
constexpr std::size_t kDifficultyCount = 3;
constexpr int kDifficultyNormalIndex = 1;
constexpr DifficultyPreset kDifficultyPresets[kDifficultyCount] = {
    {"calm", 900, 1000, 400, 150, 4},
    {"normal", 600, 800, 300, 100, 8},
    {"harsh", 400, 600, 200, 60, 12},
};

// M31-INT-01: грядка из sidecar v8 в порядке записи: ключ тайла
// (x | y<<8 | z<<16), байт флагов (1 — mature, 2 — dead), тик посева, рост
// 0..1. Ключи совпадают с набором v7, поэтому загрузчик сверяет его с farms_.
struct SavedCrop {
  std::uint32_t key = 0;
  std::uint8_t flags = 0;
  std::uint32_t planted_tick = 0;
  float growth = 0.0f;
};

// M11-INT-06 / M47-MAIN-BALANCE: рост колонии и последствия потребностей.
//   * kPopulationCap — жёсткая граница населения (1000), волна не превышает её;
//   * kMigrantWaveTicks = 1200 — волна раз в игровые сутки (D-012), 2–4
//     жителя; гейт проверяет резервы 2·future_pop еды и 1·future_pop воды,
//     прогретые EMA урожая/скота (3 суток) и покрытие производства расходу;
//   * colony-строка в лог печатается на каждой волне (не каждый тик).
constexpr std::size_t kPopulationCap = 1000;
constexpr Tick kMigrantWaveTicks = kTicksPerDay;
constexpr std::size_t kMigrantWaveMin = 2;
constexpr std::size_t kMigrantWaveMax = 4;

// M33-BAL-01: еда/вода и кормление колонии.
//   * старт 600 еды / 800 воды, потолки 2000 / 3000;
//   * ежедневно фиксированный подвоз: kFoodPerDayBase + урожай созревших грядок,
//     kWaterPerDayBase; «+1 за жителя» удалён — запас не растёт от населения;
//   * кормление: hunger < 60 и есть еда → −1 еда, satisfy_need(Hunger, 35);
//     жажда < 60 и есть вода → −1 вода, satisfy_need(Thirst, 45); не больше
//     одной порции каждого ресурса на жителя за тик;
//   * при нуле запасов голод/жажда снова убивают (NeedEffects без изменений);
//   * sc_food/sc_water/sc_fed/sc_watered входят в sidecar v3;
//     sc_food_produced/sc_food_eaten/sc_water_produced/sc_water_drunk — только
//     сессия (v9 не менялся).
constexpr std::int64_t kFoodStart = 600;
constexpr std::int64_t kWaterStart = 800;
constexpr std::int64_t kFoodCap = 2000;
constexpr std::int64_t kWaterCap = 3000;
// Базовый подвоз без масштабирования по населению (M33-BAL-01). 20 жителей
// съедают ~0.71 порции + скот, поэтому 12 еды в сутки < расхода (~13.7):
// без грядок запас честно убывает. 30 воды в сутки покрывают ~30 жителей
// (0.89 порции): после удаления «+1 за жителя» воде нужен запас на рост,
// иначе миграция встанет ровно на стартовом населении.
constexpr std::int64_t kFoodPerDayBase = 12;
constexpr std::int64_t kWaterPerDayBase = 30;
// M37-FIX-01: насос витрины (маркер 'W', sc_water_) даёт +20 воды в сутки.
// 30 + 4*20 = 110 воды/сутки покрывают ~120 жителей (0.89 порции на жителя),
// поэтому миграция больше не упирается в базовые 30, а растёт с колонией.
constexpr std::int64_t kWaterPerPumpPerDay = 20;
// Верхняя оценка дневного расхода на жителя (голод 25/сутки при порции 35 ≈
// 0.71; жажда 40 при порции 45 ≈ 0.89) округлена до 1, чтобы миграция не
// обещала колонии больше, чем она реально съест (D-012).
constexpr std::int64_t kFoodPerResidentPerDay = 1;
constexpr std::int64_t kWaterPerResidentPerDay = 1;
// Резерв на жителя, ниже которого волна мигрантов не принимается (D-012:
// 2 еды и 1 вода на future_pop = living + wave).
constexpr std::int64_t kMigrantFoodReservePerResident = 2;
constexpr std::int64_t kMigrantWaterReservePerResident = 1;
// M47-MAIN-BALANCE (D-013): культура открывает закрытое место только при
// излишке (1 + cushion) * reopen_upkeep = 2× содержания — без дребезга на
// границе излишка.
constexpr std::int64_t kCultureReopenCushionDays = 1;
constexpr float kFeedHungerThreshold = 60.0f;
constexpr float kDrinkThirstThreshold = 60.0f;
constexpr float kFoodRationPoints = 35.0f;
constexpr float kWaterRationPoints = 45.0f;
// M35-INT-01: ниже этого Hunger реплика жителя жалуется на голод. Совпадает с
// порогом кормления, но это отдельная политика витрины диалогов.
constexpr float kDialogueHungerThreshold = 60.0f;
constexpr Tick kFoodLogTicks = 200;
// «Голод» пишется в event_log не чаще раза в игровые сутки, а не каждый тик.
constexpr Tick kHungerLogTicks = kTicksPerDay;

// M14-INT-01: назначения прямоугольником (DF dig/chop/build/remove).
//   * вид: 0 dig, 1 chop, 2 build wall, 3 remove;
//   * прямоугольник нормализуется (min/max) и клипается по миру; z вне мира — 0;
//   * лимит 512 тайлов за вызов: обходим клипнутый прямоугольник row-major и
//     останавливаемся на 512-м тайле (лишние тайлы игрок назначает повторно);
//   * возврат — число реально созданных Job (add_* вернул id != 0).
constexpr std::size_t kDesignationRectLimit = 512;
constexpr int kDesignationDig = 0;
constexpr int kDesignationChop = 1;
constexpr int kDesignationBuild = 2;
constexpr int kDesignationRemove = 3;
// M23-INT-01: остальные постройки — дверь/пол/лестница (по 1 камню).
constexpr int kDesignationDoor = 4;
constexpr int kDesignationFloor = 5;
constexpr int kDesignationRamp = 6;
// M27-INT-01: kind 7 — ферма/грядки (не Job: урожай считается в дневной ветке).
// M31-INT-01: плоский kFarmFoodPerDay удалён — еду даёт сбор созревшей культуры.
constexpr int kDesignationFarm = 7;
// M47-MAIN-FIRE (D-010): 8 — тушить (вода из sc_water), 9 — поджечь дерево.
constexpr int kDesignationDouse = 8;
constexpr int kDesignationIgnite = 9;
constexpr std::uint16_t kBuildVariantStoneCost = 1;

// M47-MAIN-FIRE (D-010, docs/design/m47-fire-showcase.md §4–§5): витрина огня.
// Горюч только SiteMaterial::Wood; вода 2/6, ожог 35 Дж, молния раз в
// штормовые сутки, журнал с троттлингом 200 тиков.
constexpr std::uint8_t kShowcaseSmokeGasId = 1;
constexpr float kShowcaseFireWoodIgnitionK = 450.0f;
constexpr float kShowcaseFireWoodFuelUnits = 40.0f;
constexpr float kShowcaseFireWoodBurnRatePerS = 5.0f;
constexpr float kShowcaseFireWoodHeatDkPerS = 600.0f;
constexpr float kShowcaseFireWoodFlammability01 = 0.5f;
constexpr float kShowcaseFireCooldownDkPerS = 100.0f;
constexpr std::uint16_t kShowcaseFireBurnHazardRepeatTicks = 4;
constexpr float kShowcaseFireBurnEnergyJ = 35.0f;
constexpr float kShowcaseFireBurnPenetration = 0.5f;
constexpr Tick kShowcaseFireBurnCooldownTicks = 200;
constexpr std::int64_t kShowcaseFireDouseBurningWater = 2;
constexpr std::int64_t kShowcaseFireDouseStripWater = 6;
constexpr float kShowcaseFireDouseSkipDamp = 6.0f;
constexpr Tick kShowcaseFireLogCooldownTicks = 200;
constexpr double kShowcaseFireLightningChancePerStormDay = 0.5;
constexpr int kShowcaseFireLightningRadiusTiles = 24;
constexpr float kFireHotIntensity01 = 0.5f;
constexpr std::uint8_t kFireSmokeGrayConc = 64;
constexpr std::uint32_t kDemoStateMaxFireCells = 16384;
constexpr float kDemoStateMaxFireFuel = 1.0e6f;

// M15-INT-01: склад камня/дерева и стоимость стены.
//   * DefId заданы константами витрины: 1 — камень, 2 — дерево (реестр def
//     пока не грузится в демо, id совпадают с kShowcaseOreItem/Material);
//   * старт: 300 камня и 100 дерева; стена стоит 2 камня, снос возвращает 2;
//   * склад и цена в sidecar не входят: после load/rebuild он пересоздаётся
//     со стартовыми значениями (см. setup_stockpile).
constexpr DefId kStoneDefId = 1;
constexpr DefId kWoodDefId = 2;
constexpr std::uint16_t kBuildWallStoneCost = 2;

// M38-TRADE-01: что привозит и что теряет караван. Прибытие (Arrived) и начало
// торговли (Trading) дают еду в запас колонии (clamp kFoodCap) и камень на
// склад; ограбление (Robbed) отнимает запас еды и камень (clamp по остатку).
constexpr std::int64_t kTradeFoodPerCaravan = 40;
constexpr std::uint32_t kTradeStonePerCaravan = 20;
constexpr std::int64_t kTradeRobbedFood = 30;
constexpr std::uint16_t kTradeRobbedStone = 15;

// M19-INT-01: приём пищи по времени. Житель берёт порцию еды (Hunger < 60),
// 40 тиков ест и не двигается, затем получает +35 к Hunger. Пока ест — вторую
// порцию не берёт и не кормится повторно.
constexpr Tick kMealTicks = 40;

// Один «житель» демо: позиция в тайлах. Полноценные сущности (entities)
// подключатся позже — здесь достаточно позиции для оверлея.
struct Resident {
  Vec3i pos{};
  Needs needs{};
  Mood mood{};
  ThoughtBuffer thoughts{};
  Personality personality{};
};

// Тело и здоровье жителя (M11-INT-01). Живёт отдельным вектором, параллельным
// residents_: позиции/нужды/настроение остаются в Resident, а контрактные
// Body/Health не попадают ни в структуру сейва, ни в формат мира. Health
// владеет ранами (std::vector<Wound>), поэтому копируется по значению только
// при rebuild/load.
struct ResidentVitals {
  Body body{};
  Health health{};
  bool dead = false;
  Tick death_tick = 0;
};

constexpr std::uint32_t body_function(BodyFunction function) noexcept {
  return static_cast<std::uint32_t>(function);
}

// Компактный humanoid-план витрины: 10 частей с теми же пропорциями тканей,
// что data/bodies/humanoid.json (2/5/30/2/2/20 мм для торса). План строится
// один раз и живёт в статической переменной: build_body() его только читает.
constexpr float kShowcaseTissueRatios[6] = {0.0044f, 0.011f, 0.067f, 0.0044f, 0.0044f, 0.044f};

const BodyPlanDef& showcase_body_plan() {
  static const BodyPlanDef plan = [] {
    BodyPlanDef result;
    result.id = 1;
    result.key = "body:showcase_humanoid";
    result.name_key = "body.showcase";

    const auto add = [&result](BodyPartId id, BodyPartId parent, float relative_size,

                               std::uint32_t functions, bool vital) {
      BodyPartDef def;
      def.id = id;
      def.parent = parent;
      def.relative_size = relative_size;
      def.functions = functions;
      def.vital = vital;
      def.has_fast_tissues = true;
      for (std::size_t i = 0; i < 6; ++i) {
        def.fast_tissue_thickness_m[i] = relative_size * kShowcaseTissueRatios[i];
      }
      result.parts.push_back(std::move(def));
    };

    const std::uint32_t circulation = body_function(BodyFunction::Circulation);
    const std::uint32_t digestion = body_function(BodyFunction::Digestion);
    const std::uint32_t breathing = body_function(BodyFunction::Breathing);
    const std::uint32_t sight = body_function(BodyFunction::Sight);
    const std::uint32_t hearing = body_function(BodyFunction::Hearing);
    const std::uint32_t speech = body_function(BodyFunction::Speech);
    const std::uint32_t movement = body_function(BodyFunction::Movement);
    const std::uint32_t standing = body_function(BodyFunction::Standing);
    const std::uint32_t grip = body_function(BodyFunction::Grip);

    add(1, 0, 0.45f, circulation | digestion, true);              // торс
    add(2, 1, 0.08f, sight | hearing | breathing | speech, true); // голова
    add(3, 1, 0.07f, movement, false);                            // левая рука
    add(4, 1, 0.07f, movement, false);                            // правая рука
    add(5, 3, 0.03f, grip, false);                                // левая кисть
    add(6, 4, 0.03f, grip, false);                                // правая кисть
    add(7, 1, 0.12f, movement | standing, false);                 // левая нога
    add(8, 1, 0.12f, movement | standing, false);                 // правая нога
    add(9, 1, 0.01f, circulation, true);                          // сердце
    add(10, 1, 0.02f, breathing, true);                           // лёгкие
    return result;
  }();
  return plan;
}

// Медицинская модель витрины: кровь списывает body::HealthSystem, поэтому
// advance_blood_loss выключен явно (иначе кровь уходила бы дважды).
medical::MedicalParams showcase_medical_params() {
  medical::MedicalParams params;
  params.advance_blood_loss = false;
  return params;
}

// Индекс самой кровоточащей раны или kNoWoundIndex, если крови нет.
std::size_t worst_bleeding_wound(const Health& health) noexcept {
  std::size_t worst = medical::kNoWoundIndex;
  float best = 0.0f;
  for (std::size_t i = 0; i < health.wounds.size(); ++i) {
    if (health.wounds[i].bleeding > best) {
      best = health.wounds[i].bleeding;
      worst = i;
    }
  }
  return worst;
}

// Открытая рана: ещё кровит или ещё не зажила (size > 0). Счётчик sc_wounded.
bool has_open_wound(const Health& health, float closed_size) noexcept {
  for (const Wound& wound : health.wounds) {
    if (wound.bleeding > 0.0f || wound.size > closed_size) {
      return true;
    }
  }
  return false;
}

// Проходимый тайл для зверя: пол/пустота и нет жидкости. Та же проверка, что у
// жителей (step_residents), поэтому животные не ходят в стены и в воду.
// --- M12-MAIN-01: данные для DF-интерфейса --------------------------------

// Русское имя материала тайла (SiteMaterial пишет generator; id стабильны).
const char* site_material_label(std::uint16_t material) noexcept {
  switch (static_cast<SiteMaterial>(material)) {
  case SiteMaterial::None:
    return "ничего";
  case SiteMaterial::Soil:
    return "почва";
  case SiteMaterial::Loam:
    return "суглинок";
  case SiteMaterial::Sandstone:
    return "песчаник";
  case SiteMaterial::Limestone:
    return "известняк";
  case SiteMaterial::Granite:
    return "гранит";
  case SiteMaterial::IronOre:
    return "железная руда";
  case SiteMaterial::CopperOre:
    return "медная руда";
  case SiteMaterial::Coal:
    return "уголь";
  case SiteMaterial::Wood:
    return "дерево";
  case SiteMaterial::Rock:
    return "валун";
  case SiteMaterial::Sand:
    return "песок";
  case SiteMaterial::Clay:
    return "глина";
  }
  return "материал";
}

// true, если материал — рудная жила (для kind="ore" и глифа '*').
bool material_is_ore(std::uint16_t material) noexcept {
  const auto value = static_cast<SiteMaterial>(material);
  return value == SiteMaterial::IronOre || value == SiteMaterial::CopperOre ||
         value == SiteMaterial::Coal;
}

// --- M13-INT-01: подписи погоды и событий колонии --------------------------

const char* weather_kind_name(WeatherKind kind) noexcept {
  switch (kind) {
  case WeatherKind::Clear:
    return "clear";
  case WeatherKind::Cloudy:
    return "cloudy";
  case WeatherKind::Rain:
    return "rain";
  case WeatherKind::Storm:
    return "storm";
  case WeatherKind::Snow:
    return "snow";
  case WeatherKind::Count:
    break;
  }
  return "unknown";
}

const char* colony_event_ru(colony_events::ColonyEventKind kind) noexcept {
  switch (kind) {
  case colony_events::ColonyEventKind::MigrantPetition:
    return "петиция мигрантов";
  case colony_events::ColonyEventKind::Refugees:
    return "беженцы";
  case colony_events::ColonyEventKind::TradeOffer:
    return "торговое предложение";
  case colony_events::ColonyEventKind::RaidWarning:
    return "предупреждение о рейде";
  case colony_events::ColonyEventKind::PlagueRumor:
    return "слух о море";
  case colony_events::ColonyEventKind::DiseaseOutbreak:
    return "вспышка болезни";
  case colony_events::ColonyEventKind::CropBlight:
    return "порча урожая";
  case colony_events::ColonyEventKind::Count:
    break;
  }
  return "событие";
}

// Причина из ключа локализации ("colony.petition.drought" → "засуха").
const char* colony_reason_ru(std::string_view key) noexcept {
  const auto ends_with = [key](std::string_view suffix) {
    return key.size() >= suffix.size() &&
           key.compare(key.size() - suffix.size(), suffix.size(), suffix) == 0;
  };
  if (ends_with("drought")) {
    return "засуха";
  }
  if (ends_with("dirty_water")) {
    return "грязная вода";
  }
  if (ends_with("crowding")) {
    return "теснота";
  }
  if (ends_with("fungus")) {
    return "грибок";
  }
  if (ends_with("pests")) {
    return "вредители";
  }
  if (ends_with("overcrowding")) {
    return "перенаселение";
  }
  if (ends_with("war")) {
    return "война";
  }
  if (ends_with("plague")) {
    return "эпидемия";
  }
  if (ends_with("flood")) {
    return "паводок";
  }
  if (ends_with("purge")) {
    return "чистка";
  }
  if (ends_with("surplus")) {
    return "излишек";
  }
  if (ends_with("demand")) {
    return "спрос";
  }
  if (ends_with("festival")) {
    return "праздник";
  }
  if (ends_with("scouts")) {
    return "разведка";
  }
  if (ends_with("grudge")) {
    return "обида";
  }
  if (ends_with("greed")) {
    return "жадность";
  }
  if (ends_with("outbreak")) {
    return "вспышка";
  }
  if (ends_with("spoiled_food")) {
    return "испорченная еда";
  }
  if (ends_with("stranger")) {
    return "чужаки";
  }
  return "причина неизвестна";
}

// Ключ тайла фермы: x | y<<8 | z<<16 (мир витрины <= 255 по x/y, <= 255 по z).
std::uint32_t farm_key(int x, int y, int z) noexcept {
  return (static_cast<std::uint32_t>(x) & 0xFFu) | ((static_cast<std::uint32_t>(y) & 0xFFu) << 8u) |
         ((static_cast<std::uint32_t>(z) & 0xFFu) << 16u);
}

// UTF-8 из кодпоинта: ASCII пишется байтом, DF-символы (♠ ≈ ☺ ☻) — 2–3
// байта. get_frame_bbcode отдаёт их в RichTextLabel без маски 0x7F.
void append_glyph_utf8(std::string& out, std::uint16_t codepoint) {
  if (codepoint < 0x80u) {
    out.push_back(static_cast<char>(codepoint));
    return;
  }
  if (codepoint < 0x800u) {
    out.push_back(static_cast<char>(0xC0u | (codepoint >> 6u)));
    out.push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
    return;
  }
  out.push_back(static_cast<char>(0xE0u | (codepoint >> 12u)));
  out.push_back(static_cast<char>(0x80u | ((codepoint >> 6u) & 0x3Fu)));
  out.push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
}

// ASCII-фолбэк для get_frame(): DF-символы заменяются читаемыми ASCII.
char glyph_ascii_fallback(std::uint16_t codepoint) noexcept {
  switch (codepoint) {
  case 0x2660: // ♠ дерево
    return 'T';
  case 0x2248: // ≈ вода
    return '~';
  case 0x263A: // ☺ житель
    return '@';
  case 0x263B: // ☻ рейдер
    return 'r';
  case 0x25B2: // ▲ огонь
    return '^';
  default:
    break;
  }
  return codepoint < 0x80u ? static_cast<char>(codepoint) : '?';
}

// Проходимый тайл для зверя: пол/пустота и нет жидкости. Та же проверка, что у
// жителей (step_residents), поэтому животные не ходят в стены и в воду.
bool animal_tile_walkable(const World& world, Vec3i pos) noexcept {
  if (!world.in_bounds(pos)) {
    return false;
  }
  const Tile& tile = world.at(pos);
  if (tile.liquid != 0 && tile.liquid_level > 0) {
    return false;
  }
  return tile.type == kTileTypeFloor || tile.type == kTileTypeEmpty;
}

// Детерминированный шум для расстановки/блуждания (splitmix-финализатор).
std::uint64_t animal_noise(std::uint64_t seed, std::uint64_t index) noexcept {
  std::uint64_t value = seed + index * 0x9E3779B97F4A7C15ull;
  value ^= value >> 30u;
  value *= 0xBF58476D1CE4E5B9ull;
  value ^= value >> 27u;
  value *= 0x94D049BB133111EBull;
  value ^= value >> 31u;
  return value;
}

// Расстояние по Чебышёву в тайлах (диагональ = 1 шаг).
int chebyshev_distance(Vec3i a, Vec3i b) noexcept {
  const int dx = a.x > b.x ? static_cast<int>(a.x) - static_cast<int>(b.x)
                           : static_cast<int>(b.x) - static_cast<int>(a.x);
  const int dy = a.y > b.y ? static_cast<int>(a.y) - static_cast<int>(b.y)
                           : static_cast<int>(b.y) - static_cast<int>(a.y);
  return dx > dy ? dx : dy;
}

const char* death_cause_name(body::DeathCause cause) noexcept {
  switch (cause) {
  case body::DeathCause::None:
    return "none";
  case body::DeathCause::BloodLoss:
    return "blood loss";
  case body::DeathCause::Shock:
    return "shock";
  case body::DeathCause::VitalOrgan:
    return "vital organ";
  case body::DeathCause::Brain:
    return "brain";
  }
  return "unknown";
}

const char* medical_death_cause_name(medical::DeathCause cause) noexcept {
  switch (cause) {
  case medical::DeathCause::None:
    return "none";
  case medical::DeathCause::BloodLoss:
    return "blood loss";
  case medical::DeathCause::Shock:
    return "shock";
  case medical::DeathCause::Sepsis:
    return "sepsis";
  case medical::DeathCause::VitalOrgan:
    return "vital organ";
  case medical::DeathCause::Brain:
    return "brain";
  }
  return "unknown";
}

Needs full_needs() noexcept {
  Needs needs{};
  needs.hunger = 255;
  needs.thirst = 255;
  needs.sleep = 255;
  needs.comfort = 255;
  needs.hygiene = 255;
  needs.social = 255;
  needs.fun = 255;
  needs.safety = 255;
  return needs;
}

// Визуальный маркер витрины: глиф, цвет и подпись. Это не сущность и не тайл:
// props_ только рисуются оверлеем на своём z, поэтому генератор/симуляция о
// них ничего не знают.
struct DemoProp {
  Vec3i pos{};
  char glyph = '?';
  DfColor fg = DfColor::White;
  std::string label;
};

// worldgen пишет в Tile::type свои локальные id (SiteTile, см.
// src/worldgen/site/site_generator.hpp): общий реестр материалов ещё не
// заморожен, а рендер ждёт id из contracts/render.hpp. Это единственный
// адаптер, который нужен демо-экрану; материал (Tile::material) не трогаем,
// поэтому цвет грунта/жилы остаётся от генератора.
std::uint8_t render_type_for(SiteTile type) noexcept {
  switch (type) {
  case SiteTile::Grass:
    return kTileTypeFloor; // ходибельная поверхность
  case SiteTile::Soil:
  case SiteTile::Stone:
  case SiteTile::Ore:
  case SiteTile::Tree:
  case SiteTile::Rock:
    return kTileTypeWall;
  case SiteTile::Empty:
  case SiteTile::Air:
  case SiteTile::Cave:
    break;
  }
  return kTileTypeEmpty;
}

// Руины (20..27) пишутся поверх участка и тоже требуют адаптера к render-id:
// проходимые тайлы (комнаты/коридоры/двери/лестницы/маркеры) — пол, обшивка —
// стена. Остальные значения идут через render_type_for.
std::uint8_t render_type_for_tile(std::uint8_t type) noexcept {
  if (ruins_type_is_ruin(type)) {
    return static_cast<RuinsTile>(type) == RuinsTile::Wall ? kTileTypeWall : kTileTypeFloor;
  }
  return render_type_for(static_cast<SiteTile>(type));
}

// Собирает по одному тайлу руды на каждый z, где руда есть. Так маркеры буров
// гарантированно попадают на разные слои и не толпятся в одной жиле.
std::vector<Vec3i> collect_ore_tiles(const World& world) {
  std::vector<Vec3i> out;
  for (int z = 0; z < world.size.z; ++z) {
    bool found = false;
    for (int y = 0; y < world.size.y && !found; ++y) {
      for (int x = 0; x < world.size.x && !found; ++x) {
        const Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                      static_cast<std::int16_t>(z)};
        const Tile& tile = world.at(p);
        const auto material = static_cast<SiteMaterial>(tile.material);
        if (material == SiteMaterial::IronOre || material == SiteMaterial::CopperOre ||
            material == SiteMaterial::Coal) {
          out.push_back(p);
          found = true;
        }
      }
    }
  }
  return out;
}

// То же для воды: по одному тайлу с liquid_level > 0 на каждый z.
std::vector<Vec3i> collect_water_tiles(const World& world) {
  std::vector<Vec3i> out;
  for (int z = 0; z < world.size.z; ++z) {
    bool found = false;
    for (int y = 0; y < world.size.y && !found; ++y) {
      for (int x = 0; x < world.size.x && !found; ++x) {
        const Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                      static_cast<std::int16_t>(z)};
        const Tile& tile = world.at(p);
        if (tile.liquid != 0 && tile.liquid_level > 0) {
          out.push_back(p);
          found = true;
        }
      }
    }
  }
  return out;
}

void append_bbcode_color(std::string& out, std::uint8_t palette_index) {
  const DfRgba& color = kDfPalette[palette_index % kDfColorCount];
  char buffer[32] = {};
  std::snprintf(buffer, sizeof(buffer), "[color=#%02x%02x%02x]", static_cast<unsigned>(color.r),
                static_cast<unsigned>(color.g), static_cast<unsigned>(color.b));
  out += buffer;
}

std::string to_std_string(const godot::String& value) {
  const godot::CharString utf8 = value.utf8();
  return std::string(utf8.get_data());
}

godot::String to_godot_string(const std::string& value) {
  // M12-MAIN-01: строки витрины содержат UTF-8 (русские подписи и DF-символы
  // ♠ ≈ ☺ ☻), поэтому декодируем как UTF-8, а не как Latin-1 байты.
  return godot::String::utf8(value.c_str());
}

// Класс-мост: демо-мир, часы, жители и строковый кадр для GDScript.
class NeonDepths : public godot::Node {
  GDCLASS(NeonDepths, godot::Node)

public:
  NeonDepths() {
    renderer_.set_overlay(GlyphOverlay{&NeonDepths::highlight_scene, this});
  }
  ~NeonDepths() override = default;

  void _ready() override;

  // Совместимость с T0.6: сцена/тест может пингануть расширение.
  godot::String ping() const;

  // Генерирует участок world x world x world заново и сбрасывает часы/жителей.
  // M47-LOOP-01: start_demo = normal + обучение включено (совместимость).
  void start_demo(std::int64_t seed);
  // M47-LOOP-01: новый старт с выбором сложности (0 calm, 1 normal, 2 harsh);
  // обучение по умолчанию включено, UI может вызвать set_tutorial_enabled().
  void start_new_game(std::int64_t seed, std::int64_t difficulty_index);
  void set_tutorial_enabled(bool enabled);
  // M47-LOOP-01: локаль (LocaleTable, каталог locales/; ru/en).
  bool set_language(godot::String code);
  godot::String get_language() const;
  godot::String ui_text(godot::String key) const;
  // Двигает симуляцию на `count` тиков (Clock 20 Гц).
  void tick(std::int64_t count);
  // Копает тайл: стена/жила/жидкость превращается в пустоту. false — если
  // координата вне мира или там уже пусто.
  bool dig(int x, int y, int z);
  // Сдвигает камеру на dx/dy тайлов (клампится по миру).
  void move_camera(int dx, int dy);
  // M12-MAIN-01: данные тайла для DF-интерфейса и курсор.
  // kind: wall/floor/empty/water/tree/ore/unit/building, вне мира — void.
  godot::Dictionary get_tile_info(int x, int y, int z) const;
  void set_cursor(int x, int y, int z);
  void clear_cursor();
  // M13-INT-01: решение по петиции колонии (Accept/Decline).
  void resolve_colony_event(bool accept);
  // M14-INT-01: назначения прямоугольником (dig/chop/build/remove).
  int designate_rect(int x0, int y0, int x1, int y1, int z, int kind);
  // M15-INT-01: склад камня/дерева и стройка.
  void setup_stockpile();
  void stockpile_add(DefId def, std::uint32_t count);
  // M25-INT-01: цели колонии.
  void setup_milestones();
  void evaluate_milestones();
  // M22-INT-01: семьи/дети.
  void setup_family();
  void seed_relations();
  EntityId spawn_family_child(EntityId mother, EntityId father);
  static EntityId family_child_spawn(void* user, EntityId mother, EntityId father);
  void apply_family_grief_to(EntityId id, std::int16_t mood_delta, std::int16_t stress_delta);
  // Включает/выключает налёт рейдеров (демо-событие).
  void toggle_raid();
  std::int64_t get_tick() const;
  // Кадр среза z: `height` строк по `width` символов, строки через '\n'.
  godot::String get_frame(int width, int height, int z);
  // Тот же кадр, но с [color=#rrggbb] по палитре DF (для RichTextLabel).
  godot::String get_frame_bbcode(int width, int height, int z);
  // tick/дата/seed/камера/жители/последняя операция ввода-вывода.
  godot::Dictionary get_status() const;
  // M35-INT-01: реплика следующего живого жителя (локальный fallback).
  // {name,text,tone,index}; пустой Dictionary — живых нет.
  godot::Dictionary get_dialogue();
  // Сейв тайлов через WorldSerializer (src/save/world/**). Часы и жители в
  // формат мира не входят: после load() они восстанавливаются заново.
  bool save(godot::String path);
  bool load(godot::String path);

protected:
  static void _bind_methods();

private:
  void start_demo_impl(std::int64_t seed);
  void ensure_locales_loaded() const;
  std::string localized_text(std::string_view key) const;
  std::string localized_format(std::string_view key, std::initializer_list<LocaleArg> args) const;
  const DifficultyPreset& difficulty_preset() const;
  void reset_tutorial_state();
  void reset_player_progress_counters();
  void evaluate_tutorial();
  // M47-LOOP-01 (ревью): пересчёт progress/current/done_count по состоянию БЕЗ
  // новых выполнений и без сдвига tutorial_step — для round-trip v14/v15 load.
  void refresh_progress_arrays();
  void rebuild_world(std::uint64_t seed);
  void normalize_tiles();
  void decorate_surface();
  void place_residents();
  void place_raiders();
  void setup_work();
  void reset_scene_counters();
  void build_showcase(const RuinsLayout& ruins);
  void place_resource_markers(const std::vector<Vec3i>& ore_tiles,
                              const std::vector<Vec3i>& water_tiles);
  void add_prop(int x, int y, int z, char glyph, DfColor fg, std::string label);
  void advance_clock();
  // M31-INT-01: одни игровые сутки на грядках (рост, сбор, пересадка).
  std::int64_t tick_farms();
  // M40-LABOR-01: дневная раскладка труда (фермеры/пастухи) до tick_farms().
  void update_labor();
  // M47-MAIN-BALANCE: склад еды fresh/stored (D-012/D-019). Хелперы держат
  // sc_food_stock_ = food_storage_.total(), копят потери сверх потолка и
  // пересобирают вёдра при новом мире/load (остаток порчи транзиентен).
  void reset_food_storage(std::int64_t stored, std::int64_t fresh);
  std::int64_t add_food(FoodBucket bucket, std::int64_t units);
  std::int64_t take_food(std::int64_t units);
  std::int64_t livestock_count() const;
  void step_residents();
  void step_raiders();
  // M11-INT-01: тело/здоровье жителей, история и караваны.
  void init_vitals();
  void step_health();
  // M32-INT-02: правосудие, приговоры и очередь лечения.
  void reset_justice_systems();
  void process_justice_verdicts();
  void step_disputes();
  // M37-INT-01: ежедневные разговоры живых взрослых — мнение для form_pairs().
  void step_social_life();
  void remove_resident_at(std::size_t index);
  // M37-FIX-02: чистит граф отношений от id (исходящие и входящие рёбра) и от
  // воспоминаний о нём. Память графа — история, но изгнанного/ушедшего жителя в
  // ней быть не должно: save и так пропускает не-жителей, а in-memory граф
  // после этой чистки не держит удалённый id вовсе.
  void purge_relations_for(EntityId id);
  // M37-FIX-02: круговой обход get_dialogue() не должен после erase указывать
  // на другого жителя/за границу вектора.
  void fix_dialogue_index_after_erase(std::size_t index);
  // true — дело действительно создано (кулдаун не сработал).
  bool report_assault(EntityId attacker, std::size_t victim, float damage, Tick cooldown);
  void enqueue_wounded(std::size_t index);
  std::size_t resident_index_of(EntityId id) const;
  std::vector<EntityId> nearby_witnesses(std::size_t victim, std::size_t max_count) const;
  void push_log_line(std::string line);
  void step_raid_damage();
  void update_deaths();
  void generate_history();
  void setup_trade();
  // M38-TRADE-01: разбирает новые события TradeSystem с прошлого дня.
  void process_trade_events();
  void reset_extra_systems();
  // M11-INT-03: энергосеть, добыча и конвейеры витрины.
  void setup_industry();
  void feed_belt_from_mining();
  // M11-INT-04: приёмник ленты (плавильня) и sidecar v2.
  void sink_belt_output();
  void smelt_step();
  // M11-INT-05: дикая фауна, охота и укусы.
  void place_animals();
  void step_animals();
  void animal_bite(WildAnimal& animal, std::size_t resident);
  // M32-INT-03: домашние животные, охрана и культура.
  void setup_tamed_animals();
  void tick_tamed_animals();
  void tick_animal_breeding();
  void step_tamed_guards();
  void setup_culture();
  void tick_culture();
  // M42-INT-01: сумма содержания активных мест в целых единицах (кламп от
  // +inf/NaN) и фактическая оплата из излишка над резервом после кормления.
  std::int64_t culture_upkeep_units() const;
  void pay_culture_upkeep();
  // M33-SAVE-06: применить записи v10 поверх setup_tamed_animals()/setup_culture().
  void apply_saved_fauna_culture();
  // M34-SAVE-07: применить дела и сроки тюрьмы из v11 после setup_work().
  void apply_saved_justice();
  Vec3i find_showcase_spot(Vec3i near, int max_radius) const;
  // M11-INT-06: приток мигрантов и последствия потребностей.
  void step_migration();
  // M37-FIX-01: население = живые жители (resident_vitals_ без dead) в
  // границах min(residents_, resident_vitals_). Мёртвые не закрывают цели и
  // не блокируют мигрантов.
  std::int64_t living_count() const;
  // M37-FIX-01: вода в сутки = kWaterPerDayBase + kWaterPerPumpPerDay * насосы.
  std::int64_t water_gain_per_day() const;
  // M37-FIX-01: true — между from и to есть стена (Bresenham по тайлам, z
  // берётся у from). Пол/двери/пустота линию не блокируют.
  bool raid_line_blocked(Vec3i from, Vec3i to) const;
  bool spawn_tile_free(Vec3i pos) const;
  // M13-INT-01: погода и события колонии.
  void setup_weather();
  // M47-MAIN-FIRE: инициализация/сброс огня, разбор событий, молния, дым.
  void setup_fire();
  void process_fire_events();
  void maybe_fire_lightning();
  void apply_saved_fire();
  void clear_fire_smoke();
  bool spawn_resident();
  bool remove_last_resident();
  void poll_colony_event();
  std::string event_text_for(const colony_events::ColonyEvent& event) const;
  void draw_frame(int width, int height, int z);
  void set_io_message(std::string message);
  bool save_demo_state(const std::filesystem::path& path);
  bool load_demo_state(const std::filesystem::path& path);
  static void highlight_scene(void* user, Vec3i tile, GlyphInstance& glyph);

  World world_;
  Clock clock_{};
  SiteParams params_{};
  std::vector<Resident> residents_;
  NeedsSystem needs_system_;
  MoodSystem mood_system_;
  entt::registry power_registry_;
  std::unique_ptr<PowerSystem> power_system_;
  std::unique_ptr<mining::MiningSystem> mining_system_;
  std::unique_ptr<belts::BeltSystem> belts_;
  std::unique_ptr<JobBoard> job_board_;
  std::unique_ptr<work::WorkSystem> work_;
  // M15-INT-01: склад материалов и бухгалтерия стройки (указатель на склад
  // внутри construction_, указатель на construction — внутри WorkSystem).
  work::Stockpile stockpile_{};
  work::ConstructionSystem construction_{};
  // M16-INT-01: содержимое склада из sidecar v4 (пока сейв не прочитан — false,
  // тогда склад пересоздаётся со стартовыми запасами).
  bool loaded_stock_valid_ = false;
  std::uint32_t loaded_stock_stone_ = 0;
  std::uint32_t loaded_stock_wood_ = 0;
  entt::registry worker_registry_;
  std::vector<EntityId> worker_ids_;
  std::vector<Resident> raiders_;
  // M38-COMBAT-01: здоровье рейдеров, параллелен raiders_ (1.0 при появлении).
  // В sidecar v13 не входит: load() восстанавливает рейдеров с полным
  // здоровьем, как и остальные сессионные поля боя.
  std::vector<float> raider_health_;
  std::vector<DemoProp> props_;
  AsciiRenderer renderer_;
  RenderSnapshot snapshot_{};
  Camera camera_{};
  std::uint64_t seed_ = kDefaultSeed;
  std::int64_t dig_count_ = 0;
  bool demo_started_ = false;
  bool raid_active_ = false;
  // M35-INT-01: откуда get_dialogue() ищет следующего живого жителя. Круговой
  // обход по residents_; в сейв не входит.
  std::size_t dialogue_index_ = 0;
  // M12-MAIN-01: курсор DF-интерфейса (клик/клавиши). В сейв не входит.
  int cursor_x_ = 0;
  int cursor_y_ = 0;
  int cursor_z_ = 0;
  bool cursor_set_ = false;
  std::string io_message_ = "demo not started";
  // Счётчики витрины считаются один раз при rebuild_world, а не в каждом кадре
  // или вызове get_status.
  int sc_ore_ = 0;
  int sc_water_ = 0;
  int sc_ruins_ = 0;
  int sc_loot_ = 0;
  int sc_power_ = 0;
  int sc_machines_ = 0;
  int sc_belts_ = 0;

  // --- M11-INT-01: здоровье/медицина, история, торговля --------------------
  std::vector<ResidentVitals> resident_vitals_; // параллелен residents_
  body::HealthSystem health_system_{};
  medical::MedicalSystem medical_system_{showcase_medical_params()};
  std::int64_t sc_deaths_ = 0;  // смерти жителей за сессию
  std::int64_t sc_treated_ = 0; // наложенных бинтов (помощь медика)

  // --- M32-INT-02: правосудие и очередь лечения ---------------------------
  JusticeSystem justice_;          // дела о нападениях и приговоры
  std::vector<Tick> prison_until_; // параллелен residents_: срок тюрьмы
  std::vector<bool> exiled_;       // параллелен residents_: изгнан
  medical::TreatmentQueue treatment_queue_{showcase_medical_params()};
  std::unordered_map<EntityId, Tick> assault_cooldown_; // нападавший -> тик дела
  std::uint32_t last_judged_ = 0;                       // индекс первого неразобранного дела
  Tick next_dispute_tick_ = 0;                          // следующий бытовой конфликт жителей
  std::int64_t sc_verdicts_ = 0;                        // вынесенных приговоров за сессию
  std::int64_t sc_exiled_ = 0;                          // изгнанных жителей за сессию
  // M37-FIX-02: дела, которые restore_case отверг при load (kNoCase). Счётчик
  // вместо тихого (void): потеря дела видна в статусе, а остальные дела
  // восстанавливаются дальше.
  std::int64_t sc_justice_restore_failures_ = 0;
  // M34-INT-01: последний нападавший на жителя (волк 0x40000000+индекс, рейдер
  // 0x50000000+индекс) и тик этого нападения. Параллельны residents_; смерть в
  // пределах kMurderWindowTicks после записи заводит дело Murder.
  std::vector<EntityId> last_attacker_;
  std::vector<Tick> last_attack_tick_;
  std::int64_t sc_murders_ = 0; // дел Murder заведено за сессию

  WorldMap history_map_{};  // глобальная карта 128x128, размечена историей
  HistoryResult history_{}; // события/фракции/поселения истории-lite
  std::uint32_t history_years_ = 0;
  trade::TradeSystem trade_system_{};
  std::uint32_t trade_days_ = 0; // сколько раз вызывался advance_day
  // M38-TRADE-01: индекс первого неразобранного события TradeSystem. События
  // только дописываются, поэтому каждое начисляется ровно один раз; в load
  // курсор ставится на текущий размер (setup_trade), чтобы старые события не
  // выплачивались повторно.
  std::size_t trade_event_cursor_ = 0;
  // M38-TRADE-01: статистика сессии (в sidecar v13 не входит).
  std::int64_t sc_caravans_ = 0;    // прибытий/торговых дней караванов обработано
  std::int64_t sc_trade_food_ = 0;  // еды привезено караванами
  std::int64_t sc_trade_stone_ = 0; // камня привезено караванами

  // --- M11-INT-04: приёмник ленты, плавка и sidecar v2 ---------------------
  Vec3i smelter_pos_{}; // конец ленты: туда рисуется '&' и уходит руда
  bool smelter_placed_ = false;
  std::int64_t sc_stock_ore_ = 0;    // руда на складе плавильни, единиц
  std::int64_t sc_stock_bars_ = 0;   // слитки на складе, штук
  std::int64_t sc_bars_smelted_ = 0; // всего выплавлено слитков за сессию
  std::int64_t sc_smelt_waste_ = 0;  // снято с ленты не-руды (брак), единиц
  std::int64_t sc_smelters_ = 0;     // плавилен в витрине (0 или 1)
  // Какая версия sidecar реально прочитана (0 — файла не было). load() по ней
  // решает, сбрасывать ли новые поля (v1) или восстановить их (v2).
  std::uint32_t loaded_state_version_ = 0;
  std::uint32_t loaded_trade_days_ = 0; // trade_days_ из v2 до setup_trade()

  // --- M11-INT-05: дикая фауна --------------------------------------------
  std::vector<WildAnimal> animals_;    // 4 оленя, 2 кабана, 3 волка
  std::int64_t sc_animal_attacks_ = 0; // успешные укусы за сессию

  // --- M32-INT-03: домашние животные и культура ---------------------------
  // M33-SAVE-06: обе системы входят в sidecar v10 (id/вид/роль/доли/флаги и
  // позиции). Для v1–v9 блоков нет: setup_tamed_animals()/setup_culture()
  // пересоздают их детерминированно от мира и resident[0], как раньше.
  AnimalSystem tamed_animals_{};  // 2 козы, 2 курицы, 2 собаки-охранника
  CultureSystem culture_{};       // храм, таверна, искусство
  Rng culture_rng_{kDefaultSeed}; // сид праздников из seed_ в setup_culture()
  Tick next_culture_tick_ = 0;    // защита от повторного дневного бонуса
  std::int64_t sc_animals_ = 0;   // домашних животных сейчас
  std::int64_t sc_tamed_ = 0;     // из них приручено (tame)
  // M34-INT-01: продукция коз/кур за сессию (единицы; в sidecar не входят).
  std::int64_t sc_milk_ = 0; // надоено молока (козы)
  std::int64_t sc_eggs_ = 0; // собрано яиц (куры)
  // M34-INT-02: потомков получено (id = kAnimalChildIdBase + это число). Живёт
  // дольше сессии: после load восстанавливается по сохранённым id приплода,
  // чтобы номера детей не выдавались повторно.
  std::int64_t sc_animal_births_ = 0;
  // M40-LABOR-01: дневная раскладка труда — фермеры/пастухи и доли покрытия
  // (0..1). Сессионные: в sidecar не входят, после load считаются заново на
  // первой смене суток; sc_labor_factor_ — минимум двух долей для статуса.
  std::int64_t sc_farmers_ = 0;
  std::int64_t sc_herders_ = 0;
  std::int64_t sc_farmers_needed_ = 0;
  std::int64_t sc_herders_needed_ = 0;
  std::int64_t sc_herd_covered_ = 0;
  double sc_farm_factor_ = 1.0;
  double sc_labor_factor_ = 1.0;
  double sc_culture_bonus_ = 0.0; // mood_delta последнего дня
  std::int64_t sc_festivals_ = 0; // праздников проведено за сессию
  // M42-INT-01 / M47-MAIN-BALANCE: выпас и содержание культуры — статистика
  // сессии (в sidecar не входят; после load начинаются с нуля). sc_grazed_ —
  // сколько раз скот пасся (животное × сутки), sc_culture_upkeep_ — оплаченное
  // содержание (только еда, D-013).
  std::int64_t sc_grazed_ = 0;
  double sc_culture_upkeep_ = 0.0;
  // D-020: неоплаченный остаток содержания переносится на следующие сутки
  // (сессионный долг, в sidecar не входит), счётчики закрытия/открытия мест за
  // сессию и id последнего закрытого места для reopen-политики.
  std::int64_t sc_culture_upkeep_debt_ = 0;
  std::int64_t sc_culture_opened_ = 0;
  std::int64_t sc_culture_closed_ = 0;
  VenueId last_closed_venue_ = kNoVenue;
  // M42-INT-01: оплата содержания откладывается из дневной ветки (tick_culture)
  // до конца тика, когда жители уже прошли кормление (step_health).
  bool culture_upkeep_due_ = false;

  // --- M11-INT-06: население и потребности ---------------------------------
  std::vector<NeedEffects> resident_effects_; // параллелен residents_
  std::int64_t sc_migrants_ = 0;              // всего прибыло мигрантов
  // M19-INT-01: до какого тика житель ест (0 — не ест). Параллелен residents_.
  std::vector<Tick> meal_until_;
  std::int64_t sc_graves_ = 0; // могил добавлено (MemorialSystem)
  MemorialSystem memorial_{1024};

  // --- M22-INT-01: семьи и дети -------------------------------------------
  RelationshipGraph relations_;  // мнение жителей друг о друге
  FamilySystem family_;          // пары/браки/беременности/дети
  Rng family_rng_{kDefaultSeed}; // сид из seed_ в setup_family()
  std::int64_t sc_births_ = 0;   // родов за сессию
  // M36-INT-01: суммарное число воспоминаний графа (sc_relationship_memories).
  // mutable — get_status() const обновляет кэш для отчёта и проверок.
  mutable std::int64_t sc_relationship_memories_ = 0;

  // --- M25-INT-01 / M47-LOOP-01: цели колонии и обучение -------------------
  // Массивы фиксированной длины 10+4 (goals) и 7 (tutorial), порядок = kGoalKeys
  // / kTutorialKeys. goal_progress/tutorial_progress — текущее значение в
  // единицах кноба; у выполненных не ниже порога (монотонно).
  std::array<bool, kGoalCount> goal_done_{};
  std::array<std::int64_t, kGoalCount> goal_progress_{};
  std::int64_t goal_current_index_ = 0;
  std::int64_t goal_notice_seq_ = 0;
  std::array<bool, kTutorialStepCount> tutorial_done_{};
  std::array<std::int64_t, kTutorialStepCount> tutorial_progress_{};
  std::int64_t tutorial_step_ = 0;
  bool tutorial_enabled_ = true;
  std::int64_t tutorial_done_count_ = 0;
  int difficulty_index_ = kDifficultyNormalIndex;
  // M47-LOOP-01: счётчики петли игрока (в sidecar v14).
  std::int64_t sc_player_digs_ = 0;
  std::int64_t sc_player_builds_ = 0;
  std::int64_t sc_built_tiles_ = 0;
  std::int64_t sc_completed_jobs_ = 0;
  // M47-MAIN-WORK: сколько назначений реально создано игроком (designate_rect).
  // Повторная разметка уже размеченного тайла и возврат Blocked/Unreachable в
  // очередь нового Job не создают и счётчик не растят; стартовые 24 копки
  // витрины из setup_work() (showcase_job_ids_) тоже не считаются, чтобы
  // created и completed считали одну и ту же «работу игрока».
  std::int64_t sc_jobs_created_ = 0;
  std::int64_t sc_raid_survived_ = 0;
  bool raid_survived_credited_ = false;
  // M47-LOOP-01 (ревью): стартовые 24 копки витрины из setup_work() не
  // считаются работой игрока и не двигают цель work 25 / sc_completed_jobs.
  std::unordered_set<JobId> showcase_job_ids_;

  // --- M47-MAIN-FIRE: огонь, дым, тепло, ожоги и молния -------------------
  FireSystem fire_{};
  std::unordered_set<std::uint32_t> fire_cells_; // горящие тайлы (для save)
  std::vector<Tick> fire_burn_cooldown_;         // параллелен residents_
  std::int64_t sc_fire_ignitions_ = 0;
  std::int64_t sc_fire_burned_ = 0;
  std::int64_t sc_fire_collapses_ = 0;
  std::int64_t sc_fire_extinguished_ = 0;
  std::int64_t sc_fire_burns_ = 0;
  std::int64_t sc_fire_water_spent_ = 0;
  std::int64_t sc_fire_strikes_ = 0;
  int fire_hotspot_x_ = -1;
  int fire_hotspot_y_ = -1;
  int fire_hotspot_z_ = -1;
  std::int64_t fire_log_burned_ = 0;
  std::int64_t fire_log_collapses_ = 0;
  std::int64_t fire_log_extinguished_ = 0;
  bool fire_log_dirty_ = false;
  Tick next_fire_log_tick_ = 0;
  Tick next_fire_dropped_log_tick_ = 0;

  // Локаль: таблица ru/en загружается лениво из locales/ (_ready или первое
  // обращение). mutable — get_status()/ui_text() const подгружают её.
  mutable LocaleTable locale_table_{};
  mutable bool locales_load_attempted_ = false;
  mutable bool locales_error_logged_ = false;
  mutable std::string language_ = "ru";

  // M27-INT-01: грядки (ключи тайлов); M31-INT-01: состояние культуры на каждой
  // грядке живёт в crops_ и входит в sidecar v8.
  std::unordered_set<std::uint32_t> farms_;
  std::unordered_map<std::uint32_t, CropState> crops_;
  bool raid_happened_ = false; // рейд включали хотя бы раз
  Tick raid_start_tick_ = 0;   // тик включения текущего рейда
  // M38-COMBAT-01: убитых рейдеров за сессию (в sidecar v13 не входит).
  std::int64_t sc_raiders_killed_ = 0;

  // --- M11-INT-07 / M47-MAIN-BALANCE: еда/вода и легенды -------------------
  // Склад еды из двух ведер fresh (14 сут) и stored (180 сут) с общим
  // потолком kFoodCap (D-012/D-019). sc_food_stock_ — кеш суммы ведер.
  FoodStorage food_storage_{kFoodCap};
  EmaState harvest_ema_{};                    // EMA зачисленного урожая (alpha 0.25, 7 сут)
  EmaState animal_food_ema_{};                // EMA зачисленной продукции скота
  std::int64_t sc_food_stock_ = kFoodStart;   // запас еды колонии (порций)
  std::int64_t sc_water_stock_ = kWaterStart; // запас воды колонии (порций)
  std::int64_t sc_fed_ = 0;                   // выдано порций еды за сессию
  std::int64_t sc_watered_ = 0;               // выдано порций воды за сессию
  // M33-BAL-01 / M47-MAIN-BALANCE: статистика сессии (в sidecar не входит).
  // produced — зачисленное на склад (base + урожай + скот, без переполнения);
  // eaten — каждая списанная порция (жители и скот); spoiled/wasted/external —
  // порча ведер, потери сверх потолка и внешние поставки (караваны/трофеи).
  std::int64_t sc_food_produced_ = 0;        // произведено и зачислено еды
  std::int64_t sc_food_eaten_ = 0;           // съедено порций (жители и скот)
  std::int64_t sc_food_spoiled_ = 0;         // списано порчей ведер fresh/stored
  std::int64_t sc_food_wasted_ = 0;          // отброшено переполнением склада еды
  std::int64_t sc_food_external_ = 0;        // внешние поставки (караван/трофеи/события)
  std::int64_t sc_food_eaten_residents_ = 0; // порции жителей (без скота)
  std::int64_t sc_herd_feed_ = 0;            // корм стада за сессию, единиц
  std::int64_t sc_herd_feed_per_day_ = 0;    // корм стада на текущие сутки, единиц
  std::int64_t sc_water_produced_ = 0;       // произведено воды (подвоз/насосы)
  std::int64_t sc_water_wasted_ = 0;         // отброшено переполнением склада воды
  std::int64_t sc_water_drunk_ = 0;          // выпито порций воды
  // Урожай грядок и продукция скота за прошлые сутки (зачисленные на склад):
  // для отчёта; гейт миграции смотрит EMA.
  std::int64_t last_day_farm_harvest_ = 0;
  std::int64_t last_day_animal_food_ = 0;
  // Последняя причина отказа гейта миграции: reserve|warmup|food|water ('' —
  // последняя волна принята). Видна в статусе и event_log (не чаще раза в сутки).
  std::string sc_migration_gate_reason_;
  // Не спамить «голод» в event_log: следующий тик, когда его можно писать.
  Tick next_hunger_log_tick_ = 0;
  LegendsResult legends_{}; // герои/артефакты/осады из history_

  // --- M13-INT-01: погода и события колонии --------------------------------
  WeatherSystem weather_system_{}; // автомат погоды от seed_
  colony_events::EventGenerator event_generator_;
  colony_events::ColonyEvent pending_event_{}; // неразрешённая петиция
  // Владелец текста для pending_event_.text_key: у ColonyEvent это
  // string_view, поэтому строка живёт в члене, а не в локальной переменной.
  std::string pending_event_key_;
  bool event_pending_ = false;
  // M21-SAVE-02: v5-поля читаются в load_demo_state, но применяются в load()
  // после setup_weather(), которая сбрасывает петицию и журнал.
  bool loaded_farms_valid_ = false;
  std::vector<std::uint32_t> loaded_farms_;
  bool loaded_crops_valid_ = false;
  std::vector<SavedCrop> loaded_crops_;
  bool loaded_family_valid_ = false;
  std::vector<SavedMarriage> loaded_marriages_;
  std::vector<SavedChild> loaded_children_;
  // M32-SAVE-05: рёбра отношений из v9 (для v1–v8 блок отсутствует — граф
  // после load остаётся пустым, а не засевается симпатиями setup_family()).
  bool loaded_relations_valid_ = false;
  std::vector<SavedRelation> loaded_relations_;
  // M33-SAVE-06: домашние животные и места культуры из v10. Для v1–v9 блоков
  // нет — valid остаётся false, и после load действуют setup_*.
  bool loaded_fauna_valid_ = false;
  std::vector<SavedAnimal> loaded_animals_;
  std::vector<SavedVenue> loaded_venues_;
  // M34-SAVE-07: дела и сроки тюрьмы из v11. Для v1–v10 valid остаётся false:
  // дел/сроков в файле нет, а reset_justice_systems() уже вернул их к нулю.
  bool loaded_justice_valid_ = false;
  std::vector<SavedJusticeCase> loaded_cases_;
  bool loaded_prison_valid_ = false;
  std::vector<Tick> loaded_prison_until_;
  // M36-SAVE-08: память социальных событий из v12. Для v1–v11 valid остаётся
  // false: воспоминаний в файле нет, после load граф содержит только рёбра v9.
  bool loaded_memories_valid_ = false;
  std::vector<SavedMemory> loaded_memories_;
  // M37-SAVE-09: кулдаун разведения из v13. Для v1–v12 valid остаётся false:
  // блока нет, у восстановленных животных кулдаун 0, как раньше.
  bool loaded_animal_care_valid_ = false;
  std::vector<SavedAnimalCare> loaded_animal_cooldowns_;
  // M47-LOOP-01: блок v14 (цели/обучение/сложность/счётчики). Для v1–v13
  // valid остаётся false — значения по умолчанию (normal, обучение вкл).
  // M47-MAIN-BALANCE: блок v15 (fresh/stored, два i64). Для v1–v14 valid
  // остаётся false — load() берёт stored = прочитанный sc_food, fresh = 0.
  bool loaded_food_balance_valid_ = false;
  std::int64_t loaded_food_fresh_ = 0;
  std::int64_t loaded_food_stored_ = 0;
  // M47-MAIN-FIRE: блок v16 (активные ячейки огня). Для v1–v15 valid=false.
  bool loaded_fire_valid_ = false;
  std::vector<SavedFireCell> loaded_fire_;
  bool loaded_m47_valid_ = false;
  std::array<bool, kGoalCount> loaded_m47_goal_done_{};
  std::array<bool, kTutorialStepCount> loaded_m47_tutorial_done_{};
  bool loaded_m47_tutorial_enabled_ = true;
  int loaded_m47_difficulty_ = kDifficultyNormalIndex;
  std::int64_t loaded_m47_tutorial_step_ = -1;
  std::int64_t loaded_m47_player_digs_ = 0;
  std::int64_t loaded_m47_player_builds_ = 0;
  std::int64_t loaded_m47_built_tiles_ = 0;
  std::int64_t loaded_m47_completed_jobs_ = 0;
  std::int64_t loaded_m47_raid_survived_ = 0;
  bool loaded_pending_valid_ = false;
  colony_events::ColonyEvent loaded_pending_event_{};
  std::string loaded_pending_key_;
  std::vector<std::string> loaded_event_log_;
  std::vector<Grave> loaded_graves_;
  std::vector<std::string> event_log_; // последние 5 решённых событий
};

void NeonDepths::_bind_methods() {
  godot::ClassDB::bind_method(godot::D_METHOD("ping"), &NeonDepths::ping);
  godot::ClassDB::bind_method(godot::D_METHOD("start_demo", "seed"), &NeonDepths::start_demo);
  godot::ClassDB::bind_method(godot::D_METHOD("start_new_game", "seed", "difficulty_index"),
                              &NeonDepths::start_new_game);
  godot::ClassDB::bind_method(godot::D_METHOD("set_tutorial_enabled", "enabled"),
                              &NeonDepths::set_tutorial_enabled);
  godot::ClassDB::bind_method(godot::D_METHOD("set_language", "code"), &NeonDepths::set_language);
  godot::ClassDB::bind_method(godot::D_METHOD("get_language"), &NeonDepths::get_language);
  godot::ClassDB::bind_method(godot::D_METHOD("ui_text", "key"), &NeonDepths::ui_text);
  godot::ClassDB::bind_method(godot::D_METHOD("tick", "count"), &NeonDepths::tick);
  godot::ClassDB::bind_method(godot::D_METHOD("dig", "x", "y", "z"), &NeonDepths::dig);
  godot::ClassDB::bind_method(godot::D_METHOD("move_camera", "dx", "dy"), &NeonDepths::move_camera);
  // M12-MAIN-01: данные тайла и курсор для DF-интерфейса.
  godot::ClassDB::bind_method(godot::D_METHOD("get_tile_info", "x", "y", "z"),
                              &NeonDepths::get_tile_info);
  godot::ClassDB::bind_method(godot::D_METHOD("set_cursor", "x", "y", "z"),
                              &NeonDepths::set_cursor);
  godot::ClassDB::bind_method(godot::D_METHOD("clear_cursor"), &NeonDepths::clear_cursor);
  // M13-INT-01: Accept/Decline для петиции колонии.
  godot::ClassDB::bind_method(godot::D_METHOD("resolve_colony_event", "accept"),
                              &NeonDepths::resolve_colony_event);
  // M14-INT-01: прямоугольник назначений (0 dig, 1 chop, 2 build, 3 remove).
  godot::ClassDB::bind_method(
      godot::D_METHOD("designate_rect", "x0", "y0", "x1", "y1", "z", "kind"),
      &NeonDepths::designate_rect);
  // Раньше R в godot/ui/ascii_view.gd звал toggle_raid(), но метод не был
  // забинжен — рейд из UI не запускался (M11-INT-01).
  godot::ClassDB::bind_method(godot::D_METHOD("toggle_raid"), &NeonDepths::toggle_raid);
  godot::ClassDB::bind_method(godot::D_METHOD("get_tick"), &NeonDepths::get_tick);
  godot::ClassDB::bind_method(godot::D_METHOD("get_frame", "width", "height", "z"),
                              &NeonDepths::get_frame);
  godot::ClassDB::bind_method(godot::D_METHOD("get_frame_bbcode", "width", "height", "z"),
                              &NeonDepths::get_frame_bbcode);
  godot::ClassDB::bind_method(godot::D_METHOD("get_status"), &NeonDepths::get_status);
  // M35-INT-01: реплика NPC из локального fallback-банка (без ML/сети).
  godot::ClassDB::bind_method(godot::D_METHOD("get_dialogue"), &NeonDepths::get_dialogue);
  godot::ClassDB::bind_method(godot::D_METHOD("save", "path"), &NeonDepths::save);
  godot::ClassDB::bind_method(godot::D_METHOD("load", "path"), &NeonDepths::load);
}

void NeonDepths::_ready() {
  // Строка ниже — маркер загрузки расширения для scripts/check-godot.sh.
  godot::UtilityFunctions::print("[neon-depths] NeonDepths ready (GDExtension loaded)");
  // M47-LOOP-01: локаль грузится при первом обращении (здесь — заранее).
  ensure_locales_loaded();
  // Демо стартует сцена (godot/ui/main.gd): seed и момент старта — политика UI,
  // а не расширения. Без сцены класс отдаёт пустой кадр и не тикает.
}

godot::String NeonDepths::ping() const {
  return "pong";
}

const DifficultyPreset& NeonDepths::difficulty_preset() const {
  const int index = std::clamp(difficulty_index_, 0, static_cast<int>(kDifficultyCount) - 1);
  return kDifficultyPresets[static_cast<std::size_t>(index)];
}

void NeonDepths::ensure_locales_loaded() const {
  if (locales_load_attempted_) {
    if (locale_table_.has_locale(language_) && locale_table_.locale() != language_) {
      (void)locale_table_.set_locale(language_);
    }
    return;
  }
  locales_load_attempted_ = true;
  const auto log_failure = [this](const std::string& reason) {
    if (locales_error_logged_) {
      return;
    }
    locales_error_logged_ = true;
    godot::UtilityFunctions::print(to_godot_string("[neon-depths] locales load failed: " + reason));
  };

  std::vector<std::filesystem::path> candidates;
  candidates.reserve(4);
  std::error_code ec;
  const std::filesystem::path cwd = std::filesystem::current_path(ec);
  if (!ec) {
    candidates.push_back(cwd / "locales");
    candidates.push_back(cwd.parent_path() / "locales");
  }
  // Путь от исходника (src/main.cpp -> <repo>/locales): удобно при запуске
  // godot с --path godot, когда cwd не корень репозитория.
  const std::filesystem::path source = std::filesystem::path(__FILE__);
  if (!source.empty()) {
    candidates.push_back(source.parent_path().parent_path() / "locales");
  }

  std::filesystem::path chosen;
  for (const std::filesystem::path& dir : candidates) {
    if (dir.empty()) {
      continue;
    }
    std::error_code dir_ec;
    if (std::filesystem::is_directory(dir, dir_ec) && !dir_ec) {
      chosen = dir;
      break;
    }
  }
  if (chosen.empty()) {
    log_failure("locales directory not found");
    return;
  }
  const LocaleTable::LoadResult result = locale_table_.load_directory(chosen);
  if (!result.loaded) {
    log_failure(result.error.empty() ? std::string("unknown error") : result.error);
    return;
  }
  if (!locale_table_.has_locale(language_)) {
    if (locale_table_.has_locale("en")) {
      language_ = "en";
    } else if (locale_table_.has_locale("ru")) {
      language_ = "ru";
    }
  }
  if (locale_table_.has_locale(language_)) {
    (void)locale_table_.set_locale(language_);
  }
}

bool NeonDepths::set_language(godot::String code) {
  const std::string requested = to_std_string(code);
  if (requested != "ru" && requested != "en") {
    return false;
  }
  ensure_locales_loaded();
  if (locale_table_.has_locale(requested)) {
    if (!locale_table_.set_locale(requested)) {
      return false;
    }
  }
  // M47-LOOP-01 (ревью): если файла выбранной локали нет, язык всё равно
  // принимается; ui_text отдаст en-фолбэк, затем сам ключ (§4.3/§7.23).
  language_ = requested;
  return true;
}

godot::String NeonDepths::get_language() const {
  ensure_locales_loaded();
  return to_godot_string(language_);
}

godot::String NeonDepths::ui_text(godot::String key) const {
  return to_godot_string(localized_text(to_std_string(key)));
}

std::string NeonDepths::localized_text(std::string_view key) const {
  ensure_locales_loaded();
  if (locale_table_.has_locale(language_)) {
    if (locale_table_.locale() != language_) {
      (void)locale_table_.set_locale(language_);
    }
    return std::string(locale_table_.tr(key));
  }
  // Активной локали нет: откат на en (если есть), затем сам ключ.
  if (language_ != "en" && locale_table_.has_locale("en")) {
    (void)locale_table_.set_locale("en");
    return std::string(locale_table_.tr(key));
  }
  return std::string(key);
}

std::string NeonDepths::localized_format(std::string_view key,
                                         std::initializer_list<LocaleArg> args) const {
  ensure_locales_loaded();
  if (locale_table_.has_locale(language_)) {
    if (locale_table_.locale() != language_) {
      (void)locale_table_.set_locale(language_);
    }
    return locale_table_.tr(key, args);
  }
  if (language_ != "en" && locale_table_.has_locale("en")) {
    (void)locale_table_.set_locale("en");
    return locale_table_.tr(key, args);
  }
  return std::string(key);
}

void NeonDepths::reset_tutorial_state() {
  tutorial_done_.fill(false);
  tutorial_progress_.fill(0);
  tutorial_done_count_ = 0;
  tutorial_step_ = tutorial_enabled_ ? 0 : -1;
}

void NeonDepths::reset_player_progress_counters() {
  sc_player_digs_ = 0;
  sc_player_builds_ = 0;
  sc_built_tiles_ = 0;
  sc_completed_jobs_ = 0;
  sc_jobs_created_ = 0;
  sc_raid_survived_ = 0;
  raid_survived_credited_ = false;
}

void NeonDepths::set_tutorial_enabled(bool enabled) {
  tutorial_enabled_ = enabled;
  reset_tutorial_state();
  evaluate_milestones();
}

void NeonDepths::start_demo(std::int64_t seed) {
  difficulty_index_ = kDifficultyNormalIndex;
  tutorial_enabled_ = true;
  start_demo_impl(seed);
}

void NeonDepths::start_new_game(std::int64_t seed, std::int64_t difficulty_index) {
  const std::int64_t max_index = static_cast<std::int64_t>(kDifficultyCount) - 1;
  difficulty_index_ = static_cast<int>(std::clamp<std::int64_t>(difficulty_index, 0, max_index));
  tutorial_enabled_ = true;
  start_demo_impl(seed);
}

void NeonDepths::start_demo_impl(std::int64_t seed) {
  rebuild_world(static_cast<std::uint64_t>(seed));
  std::string line = "[neon-depths] demo world ";
  line += std::to_string(world_.size.x);
  line += "x" + std::to_string(world_.size.y);
  line += "x" + std::to_string(world_.size.z);
  line += ", seed " + std::to_string(seed_);
  line += ", surface z=" + std::to_string(kDemoSurfaceZ);
  godot::UtilityFunctions::print(to_godot_string(line));

  // Одна строка сводки витрины: удобно для headless-проверок и отчётов.
  std::string stats = "[neon-depths] showcase: props=" + std::to_string(props_.size());
  stats += ", residents=" + std::to_string(residents_.size());
  stats += ", raiders=" + std::to_string(raiders_.size());
  stats += ", ruins=" + std::to_string(sc_ruins_);
  stats += ", ore=" + std::to_string(sc_ore_);
  stats += ", water=" + std::to_string(sc_water_);
  stats += ", loot=" + std::to_string(sc_loot_);
  stats += ", power=" + std::to_string(sc_power_);
  stats += ", " + io_message_;
  godot::UtilityFunctions::print(to_godot_string(stats));

  // M11-INT-01: строки истории и торговли видны в headless-логе, поэтому
  // проверка витрины не требует UI.
  std::string history_line = "[neon-depths] history: map=";
  history_line += std::to_string(history_map_.width) + "x" + std::to_string(history_map_.height);
  history_line += ", years=" + std::to_string(history_years_);
  history_line += ", events=" + std::to_string(history_.stats.total_events);
  history_line += ", factions=" + std::to_string(history_.stats.factions);
  history_line += ", settlements=" + std::to_string(history_.stats.settlements);
  history_line += ", wars=" + std::to_string(history_.stats.wars_started);
  history_line += ", plagues=" + std::to_string(history_.stats.plagues);
  if (!history_.events.empty()) {
    const HistoryEvent& last = history_.events.back();
    history_line +=
        ", last=Y" + std::to_string(last.year) + " " + history_event_kind_name(last.kind);
  }
  godot::UtilityFunctions::print(to_godot_string(history_line));

  std::string trade_line = "[neon-depths] trade: caravans=";
  trade_line += std::to_string(trade_system_.caravan_count());
  trade_line += ", contracts=" + std::to_string(trade_system_.contract_count());
  trade_line += ", days=" + std::to_string(trade_days_);
  godot::UtilityFunctions::print(to_godot_string(trade_line));

  // M11-INT-03: сводка энергосети/добычи/ленты в headless-лог, чтобы витрина
  // проверялась без UI. Значения — состояние после setup_industry().
  const PowerSystemReport power = power_system_ ? power_system_->report() : PowerSystemReport{};
  const double battery_pct =
      power.battery_capacity_j > 0.0f
          ? 100.0 * static_cast<double>(power.battery_charge_j / power.battery_capacity_j)
          : 0.0;
  std::string industry_line = "[neon-depths] industry: power_gen=";
  industry_line += std::to_string(static_cast<int>(power.generation_w));
  industry_line += "W, demand=" + std::to_string(static_cast<int>(power.demand_w));
  industry_line += "W, served=" + std::to_string(static_cast<int>(power.served_w));
  industry_line += "W, battery=" + std::to_string(static_cast<int>(battery_pct));
  industry_line += "%, mining=";
  industry_line +=
      std::to_string(mining_system_ ? static_cast<int>(mining_system_->machine_count()) : 0);
  industry_line += ", belt_segments=";
  industry_line += std::to_string(belts_ ? static_cast<int>(belts_->segment_count()) : 0);
  industry_line += ", belt_unit_slot=";
  industry_line += std::to_string(kBeltSegmentLength);
  godot::UtilityFunctions::print(to_godot_string(industry_line));

  // M11-INT-05: сводка фауны (видна в headless-логе без UI).
  std::int64_t deer = 0;
  std::int64_t boar = 0;
  std::int64_t wolves = 0;
  for (const WildAnimal& animal : animals_) {
    if (!animal.alive) {
      continue;
    }
    if (animal.species == kSpeciesWolf) {
      ++wolves;
    } else if (animal.species == kSpeciesBoar) {
      ++boar;
    } else {
      ++deer;
    }
  }
  std::string fauna_line = "[neon-depths] fauna: animals=";
  fauna_line += std::to_string(deer + boar + wolves);
  fauna_line += ", deer=" + std::to_string(deer);
  fauna_line += ", boar=" + std::to_string(boar);
  fauna_line += ", wolf=" + std::to_string(wolves);
  // M32-INT-03: домашняя живность витрины (2 козы, 2 курицы, 2 собаки).
  fauna_line += ", domestic=" + std::to_string(sc_animals_);
  fauna_line += ", tamed=" + std::to_string(sc_tamed_);
  fauna_line += ", attacks=" + std::to_string(sc_animal_attacks_);
  // M34-INT-02: приплод домашних животных виден в headless-логе без UI.
  fauna_line += ", births=" + std::to_string(sc_animal_births_);
  godot::UtilityFunctions::print(to_godot_string(fauna_line));

  // M32-INT-03: места культуры и ожидаемый дневной бонус настроения — видно в
  // headless-логе без UI (праздники считаются только в дневной ветке).
  const CultureBonus culture_preview =
      culture_.daily_bonus(static_cast<std::uint32_t>(residents_.size()));
  std::string culture_line = "[neon-depths] culture: venues=";
  culture_line += std::to_string(culture_.venue_count());
  culture_line += ", bonus=" + std::to_string(static_cast<int>(culture_preview.mood_delta));
  culture_line += ", social=" + std::to_string(static_cast<int>(culture_preview.social_delta));
  culture_line += ", festivals=" + std::to_string(sc_festivals_);
  godot::UtilityFunctions::print(to_godot_string(culture_line));
}

void NeonDepths::rebuild_world(std::uint64_t seed) {
  seed_ = seed;
  params_ = SiteParams{};
  params_.size = Vec3i{kWorldSizeX, kWorldSizeY, kWorldSizeZ};
  params_.seed = seed_;
  params_.surface_z = kDemoSurfaceZ;
  params_.region_cell = 0;

  const auto started = std::chrono::steady_clock::now();

  // Генерируем в свежий World: сначала участок, затем в нём вырезаем руины.
  // Оба генератора детерминированы от seed и не зависят от прошлого состояния.
  World generated;
  // Витрина: плоская поверхность (amplitude 0), чтобы DF-карта читалась и
  // жители/здания не оказывались внутри холмов. Движок по-прежнему умеет
  // рельеф — это только настройка демо-участка.
  SiteConfig site_config = default_site_config(params_);
  site_config.terrain_amplitude = 0;
  const SiteGenerator generator(params_, site_config);
  generator.generate(generated);

  RuinsConfig ruins_config = default_ruins_config(params_);
  ruins_config.min_rooms = 5;
  ruins_config.max_rooms = 8;
  const RuinsGenerator ruins(params_, ruins_config);
  const RuinsLayout layout = ruins.generate(generated);

  // Руды и воду ищем по материалу/жидкости ДО нормализации Tile::type: после
  // неё руда неотличима от стены, а вода остаётся, но завязываться на неё уже
  // не нужно.
  const std::vector<Vec3i> ore_tiles = collect_ore_tiles(generated);
  const std::vector<Vec3i> water_tiles = collect_water_tiles(generated);

  world_ = std::move(generated);
  normalize_tiles();
  decorate_surface();

  clock_ = Clock{};
  dig_count_ = 0;
  demo_started_ = true;

  camera_ = Camera{};
  camera_.center =
      Vec2f{static_cast<float>(world_.size.x) * 0.5f, static_cast<float>(world_.size.y) * 0.5f};
  camera_.z = site_surface_z(params_);
  camera_.zoom = 1.0f;

  place_residents();
  place_raiders();
  build_showcase(layout);
  place_resource_markers(ore_tiles, water_tiles);
  setup_work();
  // Тела/здоровье жителей, история по свежей карте и караваны стартуют вместе
  // с миром; всё детерминировано от seed и не зависит от прошлого состояния.
  reset_extra_systems();
  // M11-INT-03: энергосеть, добыча и лента строятся от готового мира (тайлы
  // уже нормализованы, но материал/жидкость сохранены — по ним и ищем руду).
  setup_industry();
  // M11-INT-05: фауна ставится последней — ей нужен готовый мир с тайлами
  // поверхности (проходимость проверяется по Tile::type/liquid).
  place_animals();
  // M32-INT-03: домашние животные и культура — после мира и resident[0]
  // (позиции ищутся на проходимых тайлах рядом с центром).
  setup_tamed_animals();
  setup_culture();

  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - started)
                           .count();
  set_io_message("demo world generated in " + std::to_string(elapsed) + " ms");
}

void NeonDepths::normalize_tiles() {
  const int surface = site_surface_z(params_);
  for (int z = 0; z < world_.size.z; ++z) {
    for (int y = 0; y < world_.size.y; ++y) {
      for (int x = 0; x < world_.size.x; ++x) {
        const Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                        static_cast<std::int16_t>(z)};
        Tile& tile = world_.at(pos);
        // Почва/трава НА поверхности — проходимый пол. Раньше normalize_tiles
        // переводил Soil в стену, и половина поверхности была непроходимой.
        const bool surface_soil =
            z >= surface && (tile.type == static_cast<std::uint8_t>(SiteTile::Soil) ||
                             tile.type == static_cast<std::uint8_t>(SiteTile::Grass));
        tile.type =
            surface_soil ? render_type_for(SiteTile::Grass) : render_type_for_tile(tile.type);
      }
    }
  }
}

// Детерминированные деревья/валуны на поверхности: после normalize_tiles
// почва стала полом, и поле выглядело пустым. 6% деревьев и 3% камней дают
// DF-пейзаж и реальные препятствия для назначений/путей.
void NeonDepths::decorate_surface() {
  const int surface = site_surface_z(params_);
  if (surface < 0 || surface >= world_.size.z) {
    return;
  }
  for (int y = 0; y < world_.size.y; ++y) {
    for (int x = 0; x < world_.size.x; ++x) {
      const Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                      static_cast<std::int16_t>(surface)};
      Tile& tile = world_.at(pos);
      if (tile.type != kTileTypeFloor || (tile.liquid != 0 && tile.liquid_level > 0)) {
        continue;
      }
      std::uint64_t h = seed_ + 0x9E3779B97F4A7C15ull * static_cast<std::uint64_t>(x + 1);
      h ^= 0xBF58476D1CE4E5B9ull * static_cast<std::uint64_t>(y + 1);
      h ^= h >> 30u;
      h *= 0xBF58476D1CE4E5B9ull;
      h ^= h >> 27u;
      const std::uint32_t roll = static_cast<std::uint32_t>(h % 100u);
      if (roll < 6u) {
        tile.type = kTileTypeWall;
        tile.material = static_cast<std::uint16_t>(SiteMaterial::Wood);
      } else if (roll < 9u) {
        tile.type = kTileTypeWall;
        tile.material = static_cast<std::uint16_t>(SiteMaterial::Rock);
      } else {
        continue;
      }
      world_.mark_dirty(pos);
    }
  }
}

void NeonDepths::place_residents() {
  residents_.clear();
  if (world_.size.x <= 0 || world_.size.y <= 0 || world_.size.z <= 0) {
    return;
  }
  residents_.reserve(kResidentCount);
  const int center_x = static_cast<int>(world_.size.x) / 2;
  const int center_y = static_cast<int>(world_.size.y) / 2;
  const int floor_z = static_cast<int>(site_surface_z(params_));

  const auto at = [&](int x, int y) {
    int px = std::clamp(x, 0, world_.size.x - 1);
    int py = std::clamp(y, 0, world_.size.y - 1);
    // Не спавним жителя внутри дерева/валуна: ищем ближайший проходимый тайл.
    bool free = false;
    for (int radius = 0; radius <= 8 && !free; ++radius) {
      for (int dy = -radius; dy <= radius && !free; ++dy) {
        for (int dx = -radius; dx <= radius && !free; ++dx) {
          const int tx = std::clamp(px + dx, 0, world_.size.x - 1);
          const int ty = std::clamp(py + dy, 0, world_.size.y - 1);
          const Vec3i p{static_cast<std::int16_t>(tx), static_cast<std::int16_t>(ty),
                        static_cast<std::int16_t>(floor_z)};
          const Tile& tile = world_.at(p);
          if (tile.type != kTileTypeWall && (tile.liquid == 0 || tile.liquid_level == 0)) {
            px = tx;
            py = ty;
            free = true;
          }
        }
      }
    }
    Resident resident;
    resident.pos = Vec3i{static_cast<std::int16_t>(px), static_cast<std::int16_t>(py),
                         static_cast<std::int16_t>(floor_z)};
    resident.needs = full_needs();
    return resident;
  };

  residents_.push_back(at(center_x, center_y)); // игрок
  for (std::size_t i = 1; i < kResidentCount; ++i) {
    const int idx = static_cast<int>(i) - 1;
    const int dx = (idx % 6) * 2 - 5; // -5..5
    const int dy = (idx / 6) * 2 + 2; // 2,4,6,8 — ниже игрока, без наложения
    residents_.push_back(at(center_x + dx, center_y + dy));
  }
}

void NeonDepths::setup_work() {
  work_.reset();
  job_board_ = std::make_unique<JobBoard>();
  worker_registry_.clear();
  worker_ids_.clear();
  showcase_job_ids_.clear();
  work_ = std::make_unique<work::WorkSystem>(world_, *job_board_);
  work_->set_chop_item(kWoodDefId);
  // M15-INT-01: склад материалов и стройка. Пока work_ только создан —
  // setup_stockpile связывает construction_ со складом, а WorkSystem с ним.
  setup_stockpile();
  worker_ids_.reserve(residents_.size());
  for (const Resident& resident : residents_) {
    const EntityId worker = worker_registry_.create();
    // id кладём всегда, даже если add_worker вернул false: worker_ids_[i]
    // обязан соответствовать residents_[i], иначе синхронизация позиций после
    // притока мигрантов (M11-INT-06) сдвинется на чужого жителя. worker()
    // для непринятого id вернёт nullptr — цикл синхронизации это переживёт.
    (void)work_->add_worker(worker, resident.pos);
    worker_ids_.push_back(worker);
  }

  // Витрина работ: вырезаем небольшой карман на поверхности и штольню вниз.
  // Задания ставятся только на реальные стены, иначе add_dig вернёт 0.
  const int cx = static_cast<int>(world_.size.x) / 2;
  const int cy = static_cast<int>(world_.size.y) / 2;
  const int floor_z = static_cast<int>(site_surface_z(params_));
  int dig_added = 0;
  for (int dz = 0; dz >= -1 && dig_added < 24; --dz) {
    for (int dy = -2; dy <= 12 && dig_added < 24; ++dy) {
      for (int dx = -9; dx <= 9 && dig_added < 24; ++dx) {
        if (dx * dx + dy * dy > 64) {
          continue;
        }
        const Vec3i pos{static_cast<std::int16_t>(cx + dx), static_cast<std::int16_t>(cy + dy),
                        static_cast<std::int16_t>(floor_z + dz)};
        if (world_.in_bounds(pos) && world_.at(pos).type == work::kTileTypeWall) {
          // M47-LOOP-01 (ревью): запоминаем стартовые копки витрины, чтобы их
          // завершение не засчитывалось как работа игрока (цель work 25).
          const JobId initial_job = work_->add_dig(pos);
          if (initial_job != 0) {
            showcase_job_ids_.insert(initial_job);
            ++dig_added;
          }
        }
      }
    }
  }
}

// --- M25-INT-01 / M47-LOOP-01: цели колонии и обучение ---------------------

// Сброс состояния целей/рейда (новая партия, rebuild, load). Счётчики и
// обучение сбрасывают отдельные reset_* методы; проверка — evaluate_milestones.
void NeonDepths::setup_milestones() {
  goal_done_.fill(false);
  goal_progress_.fill(0);
  goal_current_index_ = 0;
  goal_notice_seq_ = 0;
  raid_happened_ = false;
  raid_start_tick_ = 0;
  raid_survived_credited_ = false;
}

// Проверка целей 10+4 и обучения (раз в 20 тиков и сразу после
// start_new_game/load). Повторная фиксация идемпотентна: выполненная цель
// остаётся выполненной, notice_seq растёт только при новом выполнении.
void NeonDepths::evaluate_milestones() {
  // M37-FIX-01: цели считают живых, а не размер residents_.
  const std::int64_t living = living_count();
  // «Пережить рейд»: с начала рейда прошли игровые сутки (1200 тиков) и в
  // колонии есть живые. Считается один раз на рейд (credited).
  if (raid_happened_ && !raid_survived_credited_ &&
      clock_.tick >= raid_start_tick_ + kTicksPerDay && living > 0) {
    ++sc_raid_survived_;
    raid_survived_credited_ = true;
  }
  const std::int64_t values[kGoalCount] = {
      sc_completed_jobs_,                                          // work
      sc_built_tiles_,                                             // shelter
      static_cast<std::int64_t>(farms_.size()),                    // farm
      living,                                                      // pop25
      sc_stock_bars_,                                              // bars
      static_cast<std::int64_t>(trade_days_),                      // trade
      static_cast<std::int64_t>(family_.married_count()),          // families
      sc_raid_survived_,                                           // raid
      living,                                                      // pop50
      living,                                                      // pop100
      static_cast<std::int64_t>(stockpile_.count_of(kStoneDefId)), // stone500
      sc_stock_bars_,                                              // bars500
      living,                                                      // pop500
      living,                                                      // pop1000
  };
  for (std::size_t i = 0; i < kGoalCount; ++i) {
    if (goal_done_[i]) {
      goal_progress_[i] = std::max(values[i], kGoalTargets[i]);
      continue;
    }
    goal_progress_[i] = values[i];
    if (values[i] < kGoalTargets[i]) {
      continue;
    }
    goal_done_[i] = true;
    goal_progress_[i] = std::max(values[i], kGoalTargets[i]);
    ++goal_notice_seq_;
    // Строка цели в event_log — на языке, активном в момент выполнения.
    const std::string title = localized_text(std::string("goal.") + kGoalKeys[i] + ".title");
    const std::string line =
        "[neon-depths] " + localized_format("hud.goal_done", {{"title", title}});
    push_log_line(line);
    godot::UtilityFunctions::print(to_godot_string(line));
    set_io_message(line);
  }
  std::int64_t current = -1;
  for (std::size_t i = 0; i < kGoalCountCore; ++i) {
    if (!goal_done_[i] && current < 0) {
      current = static_cast<std::int64_t>(i);
    }
  }
  // §7.4 acceptance: после 10/10 основных goal_current_index = 10. Расхождение
  // с таблицей §5.7 («-1») закрывается doc-fix D-024; UI читает 10.
  if (current < 0) {
    current = static_cast<std::int64_t>(kGoalCountCore);
  }
  goal_current_index_ = current;
  evaluate_tutorial();
}

// Обучение: 7 шагов-подсказок по состоянию, без модальных окон и блокировки.
// Активный шаг — первый незакрытый; закрывается по условию шага и никогда не
// открывается заново. Выключенное обучение: step = -1, done_count = 0.
void NeonDepths::evaluate_tutorial() {
  const std::int64_t living = living_count();
  const std::int64_t values[kTutorialStepCount] = {
      sc_player_digs_,
      sc_player_builds_,
      static_cast<std::int64_t>(farms_.size()),
      living,
      sc_stock_bars_,
      static_cast<std::int64_t>(trade_days_),
      sc_raid_survived_,
  };
  if (!tutorial_enabled_) {
    tutorial_done_.fill(false);
    tutorial_progress_.fill(0);
    tutorial_done_count_ = 0;
    tutorial_step_ = -1;
    return;
  }
  std::size_t step = 0;
  while (step < kTutorialStepCount && tutorial_done_[step]) {
    ++step;
  }
  while (step < kTutorialStepCount && values[step] >= kTutorialTargets[step]) {
    tutorial_done_[step] = true;
    ++step;
  }
  std::int64_t done_count = 0;
  for (std::size_t i = 0; i < kTutorialStepCount; ++i) {
    if (tutorial_done_[i]) {
      ++done_count;
      tutorial_progress_[i] = std::max(values[i], kTutorialTargets[i]);
    } else {
      tutorial_progress_[i] = values[i];
    }
  }
  tutorial_done_count_ = done_count;
  tutorial_step_ =
      step < kTutorialStepCount ? static_cast<std::int64_t>(step) : static_cast<std::int64_t>(-1);
}

// M47-LOOP-01 (ревью): после load v14/v15 цели/обучение уже восстановлены из
// файла как есть (acceptance §7.9: round-trip сохраняет goal_done/
// goal_current_index/tutorial_step). Поэтому здесь только пересчитываем
// progress и сводные поля по состоянию, не закрывая новые цели и не сдвигая
// шаг обучения.
void NeonDepths::refresh_progress_arrays() {
  const std::int64_t living = living_count();
  const std::int64_t values[kGoalCount] = {
      sc_completed_jobs_,                                          // work
      sc_built_tiles_,                                             // shelter
      static_cast<std::int64_t>(farms_.size()),                    // farm
      living,                                                      // pop25
      sc_stock_bars_,                                              // bars
      static_cast<std::int64_t>(trade_days_),                      // trade
      static_cast<std::int64_t>(family_.married_count()),          // families
      sc_raid_survived_,                                           // raid
      living,                                                      // pop50
      living,                                                      // pop100
      static_cast<std::int64_t>(stockpile_.count_of(kStoneDefId)), // stone500
      sc_stock_bars_,                                              // bars500
      living,                                                      // pop500
      living,                                                      // pop1000
  };
  for (std::size_t i = 0; i < kGoalCount; ++i) {
    goal_progress_[i] = goal_done_[i] ? std::max(values[i], kGoalTargets[i]) : values[i];
  }
  std::int64_t current = -1;
  for (std::size_t i = 0; i < kGoalCountCore; ++i) {
    if (!goal_done_[i] && current < 0) {
      current = static_cast<std::int64_t>(i);
    }
  }
  if (current < 0) {
    current = static_cast<std::int64_t>(kGoalCountCore);
  }
  goal_current_index_ = current;

  const std::int64_t tutorial_values[kTutorialStepCount] = {
      sc_player_digs_,
      sc_player_builds_,
      static_cast<std::int64_t>(farms_.size()),
      living,
      sc_stock_bars_,
      static_cast<std::int64_t>(trade_days_),
      sc_raid_survived_,
  };
  if (!tutorial_enabled_) {
    tutorial_done_.fill(false);
    tutorial_progress_.fill(0);
    tutorial_done_count_ = 0;
    tutorial_step_ = -1;
    return;
  }
  std::int64_t done_count = 0;
  for (std::size_t i = 0; i < kTutorialStepCount; ++i) {
    if (tutorial_done_[i]) {
      ++done_count;
      tutorial_progress_[i] = std::max(tutorial_values[i], kTutorialTargets[i]);
    } else {
      tutorial_progress_[i] = tutorial_values[i];
    }
  }
  tutorial_done_count_ = done_count;
}

// --- M22-INT-01: семьи и дети ---------------------------------------------

// Свежая колония: граф отношений и FamilySystem чистые, Rng от seed_. Пары
// ещё не созданы — их формирует form_pairs() на первом игровом дне.
void NeonDepths::setup_family() {
  relations_.clear();
  family_.clear();
  family_rng_ = Rng{seed_ ^ 0x9E3779B97F4A7C15ull};
  sc_births_ = 0;
  sc_relationship_memories_ = 0;
  // Витрина сжимает время семьи: 9 месяцев (252 дня) и 1/200 на пару не
  // влезают в демо-сессию, а мигранты заполняют cap 1000 раньше. 8 дней
  // беременности и 1/60 на пару дают редкие, но видимые роды; пара по-прежнему
  // требует взаимного мнения >= 50 (form_pairs), т.е. «мгновенного бума» нет.
  FamilyTuning tuning;
  tuning.gestation_days = 8;
  tuning.daily_pregnancy_chance = 1.0f / 60.0f;
  family_.set_tuning(tuning);
  seed_relations();
}

// Взаимные симпатии 55 (выше порога пары 50, но не 100 — иначе мгновенный
// демографический взрыв): соседи по worker_ids_ (i,i+1) и (i,i+2). Новые
// жители (мигранты, дети) связей не получают — так и задумано.
void NeonDepths::seed_relations() {
  relations_.clear();
  for (std::size_t i = 0; i < worker_ids_.size(); ++i) {
    for (std::size_t step = 1; step <= 2; ++step) {
      const std::size_t j = i + step;
      if (j >= worker_ids_.size() || worker_ids_[i] == kNoEntity || worker_ids_[j] == kNoEntity) {
        continue;
      }
      (void)relations_.set_opinion(worker_ids_[i], worker_ids_[j], 55);
      (void)relations_.set_opinion(worker_ids_[j], worker_ids_[i], 55);
    }
  }
}

// M37-INT-01: ежедневная социальная жизнь. Стартовые соседи получают взаимные
// 55 в seed_relations(), но мигранты и выросшие дети связей не получают, а
// суточное затухание (decay + tick_decay) к нулю обнуляет старые мнения —
// через ~30 дней form_pairs() некого сводить, и sc_families падает до 0.
// Здесь до form_pairs() живые взрослые разговаривают: до 32 пар в сутки,
// Talk 3 вперёд / 2 обратно и память 20/15. Пара набирает взаимные 50 за
// ~7 дней ежедневных разговоров, после чего form_pairs() заключает брак и
// исключает её из следующих дней (женатых пропускаем сразу).
// Окно из 32 пар сдвигается по списку взрослых раз в 14 суток (эпоха от
// clock_.tick, а не от clock_.day: день заворачивается каждый месяц), поэтому
// в социальную жизнь попадают новые мигранты, а не только стартовые 20.
void NeonDepths::step_social_life() {
  constexpr std::size_t kMaxTalksPerDay = 32;
  constexpr std::uint32_t kWindowDays = 14;
  constexpr std::uint32_t kTicksPerWindow = kWindowDays * kTicksPerDay;

  const std::size_t count = std::min(worker_ids_.size(), residents_.size());
  if (count < 2) {
    return;
  }

  // Живые взрослые в порядке индексов: не dead, не ребёнок семьи, есть
  // запись в WorkSystem (worker_ids_ != kNoEntity держится и после load).
  std::vector<std::size_t> adults;
  adults.reserve(count);
  for (std::size_t i = 0; i < count; ++i) {
    if (worker_ids_[i] == kNoEntity) {
      continue;
    }
    if (i < resident_vitals_.size() && resident_vitals_[i].dead) {
      continue;
    }
    if (family_.is_child(worker_ids_[i])) {
      continue;
    }
    adults.push_back(i);
  }
  const std::size_t population = adults.size();
  if (population < 2) {
    return;
  }

  const std::size_t epoch = static_cast<std::size_t>(clock_.tick / kTicksPerWindow);
  const std::size_t start = (epoch * kMaxTalksPerDay) % population;

  // Соседние по списку взрослые: (k, k+1). Женатые пары пропускаем (их
  // form_pairs() всё равно исключает), но сканирование продолжаем, чтобы
  // занять освободившиеся сутки следующими кандидатами.
  std::size_t made = 0;
  for (std::size_t step = 0; step < population && made < kMaxTalksPerDay; ++step) {
    const std::size_t k = (start + step) % population;
    const std::size_t a = adults[k];
    const std::size_t b = adults[(k + 1) % population];
    const EntityId id_a = worker_ids_[a];
    const EntityId id_b = worker_ids_[b];
    if (id_a == kNoEntity || id_b == kNoEntity || id_a == id_b) {
      continue;
    }
    if (family_.is_married(id_a) || family_.is_married(id_b)) {
      continue;
    }
    (void)apply_social_event(relations_, id_a, id_b, SocialEvent::Talk, 3);
    (void)apply_social_event(relations_, id_b, id_a, SocialEvent::Talk, 2);
    (void)relations_.record_memory(id_a, id_b, SocialEvent::Talk, clock_.tick, 20);
    (void)relations_.record_memory(id_b, id_a, SocialEvent::Talk, clock_.tick, 15);
    ++made;
  }
}

// Роды: новый житель через общий spawn_resident() (Body/Health/WorkSystem,
// инварианты worker_ids_/vitals/meal сохраняются). Возврат — id новорождённого
// или kNoEntity, если населения уже cap.
EntityId NeonDepths::spawn_family_child(EntityId mother, EntityId father) {
  (void)mother;
  (void)father;
  if (!spawn_resident() || worker_ids_.empty()) {
    return kNoEntity;
  }
  ++sc_births_;
  return worker_ids_.back();
}

EntityId NeonDepths::family_child_spawn(void* user, EntityId mother, EntityId father) {
  auto* self = static_cast<NeonDepths*>(user);
  if (self == nullptr) {
    return kNoEntity;
  }
  return self->spawn_family_child(mother, father);
}

// Применяет горе к Mood жителя с данным EntityId (нет записи — no-op).
void NeonDepths::apply_family_grief_to(EntityId id, std::int16_t mood_delta,
                                       std::int16_t stress_delta) {
  for (std::size_t j = 0; j < worker_ids_.size() && j < residents_.size(); ++j) {
    if (worker_ids_[j] != id) {
      continue;
    }
    apply_family_grief(residents_[j].mood, mood_delta, stress_delta);
    return;
  }
}

// --- M15-INT-01: склад камня/дерева и стройка ------------------------------

// Свежий склад: 300 камня и 100 дерева (ItemStack::count — байт, поэтому
// камень кладётся двумя стеками 255+45). construction_ всегда смотрит на
// stockpile_, WorkSystem — на construction_; members живут весь срок класса,
// поэтому указатели стабильны и после load/rebuild остаются валидными.
void NeonDepths::setup_stockpile() {
  stockpile_.clear();
  stockpile_.set_max_stacks(0); // без ограничения на число стеков
  stockpile_.set_pos(Vec3i{static_cast<std::int16_t>(world_.size.x / 2),
                           static_cast<std::int16_t>(world_.size.y / 2), site_surface_z(params_)});
  // ItemStack::count — байт (≤255), поэтому большие запасы кладутся стеками.
  // M47-LOOP-01: стартовый камень/дерево зависят от сложности (D-008).
  const DifficultyPreset& preset = difficulty_preset();
  stockpile_add(kStoneDefId, preset.stone);
  stockpile_add(kWoodDefId, preset.wood);
  construction_.set_store(&stockpile_);
  if (work_) {
    work_->set_construction(&construction_);
  }
}

// Кладёт `count` единиц предмета `def` стеками по 255 (add сам разбивает, но
// явные стеки проще читать в сейве/статусе).
void NeonDepths::stockpile_add(DefId def, std::uint32_t count) {
  while (count > 0) {
    ItemStack stack;
    stack.def = def;
    stack.count = static_cast<std::uint8_t>(std::min<std::uint32_t>(count, 255u));
    if (!stockpile_.add(stack)) {
      return; // склад с лимитом стеков заполнен — остаток не кладём
    }
    count -= stack.count;
  }
}

void NeonDepths::place_raiders() {
  raiders_.clear();
  // M38-COMBAT-01: здоровье живёт строго параллельно raiders_.
  raider_health_.clear();
  if (world_.size.x <= 0 || world_.size.y <= 0 || world_.size.z <= 0) {
    return;
  }
  // M47-LOOP-01: число рейдеров задаёт сложность (D-008).
  const std::size_t raider_count = difficulty_preset().raiders;
  raiders_.reserve(raider_count);
  const int floor_z = static_cast<int>(site_surface_z(params_));
  const int y_center = static_cast<int>(world_.size.y) / 2;
  const int edge_x = static_cast<int>(world_.size.x) - 4;
  for (std::size_t i = 0; i < raider_count; ++i) {
    const int y = y_center + static_cast<int>(i) - static_cast<int>(raider_count / 2);
    raiders_.push_back(
        Resident{Vec3i{static_cast<std::int16_t>(std::clamp(edge_x, 0, world_.size.x - 1)),
                       static_cast<std::int16_t>(std::clamp(y, 0, world_.size.y - 1)),
                       static_cast<std::int16_t>(floor_z)}});
  }
  raider_health_.assign(raiders_.size(), kRaiderMaxHealth);
}

// --- M11-INT-01: жители, история, торговля ---------------------------------

// Тела строятся заново: план один, а части/ткани у каждого жителя свои.
void NeonDepths::init_vitals() {
  resident_vitals_.clear();
  // Запас под потолок населения: push_back мигрантов не переаллоцирует
  // resident_vitals_ и не ломает заимствованные указатели TreatmentQueue.
  resident_vitals_.reserve(std::max<std::size_t>(resident_vitals_.capacity(), kPopulationCap));
  resident_vitals_.resize(residents_.size());
  for (ResidentVitals& vitals : resident_vitals_) {
    vitals.body = body::build_body(showcase_body_plan());
    vitals.health = Health{};
    vitals.dead = false;
    vitals.death_tick = 0;
  }
  // Эффекты потребностей (M11-INT-06) стартуют нейтральными: сытые жители.
  resident_effects_.assign(residents_.size(), NeedEffects{});
  // M19-INT-01: никто ещё не ест.
  meal_until_.assign(residents_.size(), 0);
  // M32-INT-02: приговоры начинаются с чистого листа.
  prison_until_.assign(residents_.size(), 0);
  exiled_.assign(residents_.size(), false);
  // M34-INT-01: нападений ещё не было — дела об убийстве не из чего строить.
  last_attacker_.assign(residents_.size(), kNoEntity);
  last_attack_tick_.assign(residents_.size(), 0);
}

// --- M32-INT-02: правосудие, приговоры, лечение ---------------------------

// Журнал витрины держит пять последних строк; все подсистемы пишут через этот
// helper, чтобы не дублировать обрезку.
void NeonDepths::push_log_line(std::string line) {
  event_log_.push_back(std::move(line));
  if (event_log_.size() > 5) {
    event_log_.erase(event_log_.begin());
  }
}

// Индекс жителя в residents_/worker_ids_ по EntityId. residents_.size(), если
// сущность не житель (волк, рейдер, чужой предмет).
std::size_t NeonDepths::resident_index_of(EntityId id) const {
  if (id == kNoEntity) {
    return residents_.size();
  }
  for (std::size_t i = 0; i < worker_ids_.size() && i < residents_.size(); ++i) {
    if (worker_ids_[i] == id) {
      return i;
    }
  }
  return residents_.size();
}

// До `max_count` ближайших живых жителей вокруг жертвы (их worker_ids_).
// Свидетели не могут быть жертвой и повторяться; kNoEntity отбрасывается.
std::vector<EntityId> NeonDepths::nearby_witnesses(std::size_t victim,
                                                   std::size_t max_count) const {
  std::vector<EntityId> witnesses;
  if (victim >= residents_.size() || max_count == 0) {
    return witnesses;
  }
  const Vec3i from = residents_[victim].pos;
  std::vector<std::pair<int, std::size_t>> candidates;
  candidates.reserve(residents_.size());
  for (std::size_t j = 0; j < residents_.size() && j < worker_ids_.size(); ++j) {
    if (j == victim || worker_ids_[j] == kNoEntity) {
      continue;
    }
    if (j < resident_vitals_.size() && resident_vitals_[j].dead) {
      continue;
    }
    candidates.emplace_back(chebyshev_distance(from, residents_[j].pos), j);
  }
  std::sort(candidates.begin(), candidates.end(),
            [](const auto& a, const auto& b) { return a.first < b.first; });
  const std::size_t take = std::min(max_count, candidates.size());
  witnesses.reserve(take);
  for (std::size_t k = 0; k < take; ++k) {
    witnesses.push_back(worker_ids_[candidates[k].second]);
  }
  return witnesses;
}

// Регистрирует нападение как дело, соблюдая кулдаун на нападающего: за 100
// тиков волк/рейдер создаёт не больше одного дела, иначе трибунал тонул бы в
// однотипных приговорах. Невалидная запись кулдаун не сдвигает.
bool NeonDepths::report_assault(EntityId attacker, std::size_t victim, float damage,
                                Tick cooldown) {
  if (victim >= worker_ids_.size() || worker_ids_[victim] == kNoEntity) {
    return false;
  }
  const auto last = assault_cooldown_.find(attacker);
  if (last != assault_cooldown_.end() && clock_.tick < last->second + cooldown) {
    return false;
  }
  // M36-INT-01: обвиняемый не может быть свидетелем по своему делу —
  // is_valid_crime отвергает такой CrimeRecord целиком. У бытовой ссоры
  // нападавший почти всегда ближайший сосед жертвы и попадал в список
  // свидетелей, поэтому дело молча не создавалось (кулдаун не сдвигался).
  std::vector<EntityId> witnesses = nearby_witnesses(victim, kJusticeMaxWitnesses);
  witnesses.erase(std::remove(witnesses.begin(), witnesses.end(), attacker), witnesses.end());
  const CaseId case_id = justice_.report_assault(attacker, worker_ids_[victim],
                                                 std::move(witnesses), {}, damage, clock_.tick);
  if (case_id == JusticeSystem::kNoCase) {
    return false;
  }
  assault_cooldown_[attacker] = clock_.tick;
  return true;
}

// Чистое состояние правосудия/лечения: дела, сроки, изгнание и очередь не
// входят в sidecar и после load/rebuild строятся заново.
void NeonDepths::reset_justice_systems() {
  justice_.clear();
  assault_cooldown_.clear();
  last_judged_ = 0;
  sc_verdicts_ = 0;
  sc_exiled_ = 0;
  sc_justice_restore_failures_ = 0;
  // M34-INT-01: дела Murder тоже сессионные (justice_.clear() их уже убрал).
  sc_murders_ = 0;
  prison_until_.assign(residents_.size(), 0);
  exiled_.assign(residents_.size(), false);
  last_attacker_.assign(residents_.size(), kNoEntity);
  last_attack_tick_.assign(residents_.size(), 0);
  treatment_queue_ = medical::TreatmentQueue(showcase_medical_params());
}

// Ставит раненого в очередь лечения, если он ещё не в ней. Триаж: кровь ниже
// 0.6 или артериальное кровотечение — Immediate, иначе Delayed; уход — бинт,
// при заметной инфекции раны — антисептик.
void NeonDepths::enqueue_wounded(std::size_t index) {
  if (index >= resident_vitals_.size() || index >= worker_ids_.size()) {
    return;
  }
  ResidentVitals& vitals = resident_vitals_[index];
  const EntityId patient = worker_ids_[index];
  if (vitals.dead || patient == kNoEntity || treatment_queue_.active(patient)) {
    return;
  }
  const float closed_size = medical_system_.params().closed_wound_size_m;
  std::size_t wound = medical::kNoWoundIndex;
  float best_bleeding = 0.0f;
  for (std::size_t w = 0; w < vitals.health.wounds.size(); ++w) {
    const Wound& candidate = vitals.health.wounds[w];
    const bool open = candidate.bleeding > 0.0f || candidate.size > closed_size;
    if (!open) {
      continue;
    }
    if (wound == medical::kNoWoundIndex || candidate.bleeding > best_bleeding) {
      wound = w;
      best_bleeding = candidate.bleeding;
    }
  }
  if (wound == medical::kNoWoundIndex) {
    return;
  }
  const Wound& target = vitals.health.wounds[wound];
  const medical::CareKind care =
      target.infection > 0.2f ? medical::CareKind::Antiseptic : medical::CareKind::Bandage;
  const medical::TriagePriority priority = (vitals.health.blood < 0.6f || target.arterial)
                                               ? medical::TriagePriority::Immediate
                                               : medical::TriagePriority::Delayed;
  (void)treatment_queue_.enqueue(patient, &vitals.body, &vitals.health, priority, care, wound,
                                 clock_.tick);
}

// Бытовой конфликт: раз в три дня самый стрессированный житель срывается на
// ближайшего соседа. Дело уходит в JusticeSystem с жителем-обвиняемым, поэтому
// трибунал может реально применить порку/изгнание, а не только вынести
// приговор за нападение волка (такие дела остаются в журнале «вне колонии»).
void NeonDepths::step_disputes() {
  if (clock_.tick < next_dispute_tick_ || residents_.size() < 4 || worker_ids_.size() < 4) {
    return;
  }
  next_dispute_tick_ = clock_.tick + 3u * kTicksPerDay;
  std::size_t actor = residents_.size();
  int worst_stress = 0;
  for (std::size_t i = 0; i < residents_.size() && i < worker_ids_.size(); ++i) {
    if (i < resident_vitals_.size() && resident_vitals_[i].dead) {
      continue;
    }
    if (worker_ids_[i] == kNoEntity || (i < exiled_.size() && exiled_[i]) ||
        (i < prison_until_.size() && prison_until_[i] > clock_.tick)) {
      continue;
    }
    const int stress = static_cast<int>(residents_[i].mood.stress);
    if (stress > worst_stress) {
      worst_stress = stress;
      actor = i;
    }
  }
  if (actor >= residents_.size() || worst_stress < 55) {
    return;
  }
  std::size_t victim = residents_.size();
  int best_distance = 1 << 30;
  for (std::size_t j = 0; j < residents_.size() && j < worker_ids_.size(); ++j) {
    if (j == actor || worker_ids_[j] == kNoEntity) {
      continue;
    }
    if (j < resident_vitals_.size() && resident_vitals_[j].dead) {
      continue;
    }
    if ((j < exiled_.size() && exiled_[j]) ||
        (j < prison_until_.size() && prison_until_[j] > clock_.tick)) {
      continue;
    }
    const int distance = chebyshev_distance(residents_[actor].pos, residents_[j].pos);
    if (distance < best_distance) {
      best_distance = distance;
      victim = j;
    }
  }
  if (victim >= residents_.size()) {
    return;
  }
  // Тяжёлый срыв (stress >= 85) — серьёзное нападение, вплоть до изгнания;
  // обычный — драка с поркой.
  const float damage = worst_stress >= 85 ? 0.6f : 0.25f;
  if (!report_assault(worker_ids_[actor], victim, damage, 3u * kTicksPerDay)) {
    return; // дело не создано (кулдаун нападавшего) — отношений не трогаем
  }
  // M37-FIX-02: ссора снижает мнение в обе стороны на -10/-6 (жертва — слабее).
  // apply_social_event(Fight) здесь не годится: Fight даёт -25, умноженное на
  // intensity, зажимается в -100, и одна ссора обнуляла отношение. Память
  // Fight 70/40 пишется явно с реальным тиком ссоры — tick_decay считает её
  // свежей (иначе запись с tick=0 выглядела бы старше 7 суток сразу).
  const EntityId actor_id = worker_ids_[actor];
  const EntityId victim_id = worker_ids_[victim];
  (void)relations_.adjust_opinion(actor_id, victim_id, -10);
  (void)relations_.adjust_opinion(victim_id, actor_id, -6);
  // Флаги повторяют политику Fight: дружба снимается, вражда/обида ставится
  // по текущему мнению. Без этого ссора меняла бы только число, а UI/AI
  // продолжали бы видеть «друга».
  const auto refresh_dispute_flags = [this](EntityId from, EntityId to) {
    (void)relations_.clear_flags(from, to, relation_flags::kFriend);
    const int opinion = relations_.opinion(from, to);
    if (opinion <= kGrudgeOpinion) {
      (void)relations_.add_flags(from, to, relation_flags::kGrudge);
    } else if (opinion <= kRivalOpinion) {
      (void)relations_.add_flags(from, to, relation_flags::kRival);
    }
  };
  refresh_dispute_flags(actor_id, victim_id);
  refresh_dispute_flags(victim_id, actor_id);
  (void)relations_.record_memory(actor_id, victim_id, SocialEvent::Fight, clock_.tick, 70);
  (void)relations_.record_memory(victim_id, actor_id, SocialEvent::Fight, clock_.tick, 40);
}

// Удаляет жителя из всех параллельных массивов витрины. Используется
// изгнанием: изгнанный больше не живёт в колонии, не ест, не работает и не
// попадает в население. Очередь лечения сбрасывается целиком, потому что она
// держит raw Body*/Health* внутрь resident_vitals_ и после erase они сдвинутся.
void NeonDepths::remove_resident_at(std::size_t index) {
  if (index >= residents_.size()) {
    return;
  }
  const EntityId id = index < worker_ids_.size() ? worker_ids_[index] : kNoEntity;
  if (id != kNoEntity) {
    treatment_queue_.cancel(id);
    if (work_) {
      (void)work_->remove_worker(id);
    }
    (void)family_.on_death(id);
    // M37-FIX-02: изгнанного больше нет среди жителей — нападавший-житель не
    // должен держать кулдаун и «висеть» в map после erase.
    assault_cooldown_.erase(id);
    // M37-FIX-02: граф чистится, пока worker_ids_ ещё содержат всех: рёбра в
    // обе стороны и память о жителе не должны пережить его изгнание.
    purge_relations_for(id);
  }
  const auto erase_at = [index](auto& list) {
    if (index < list.size()) {
      list.erase(list.begin() + static_cast<std::ptrdiff_t>(index));
    }
  };
  erase_at(residents_);
  erase_at(resident_vitals_);
  erase_at(resident_effects_);
  erase_at(worker_ids_);
  erase_at(meal_until_);
  erase_at(prison_until_);
  erase_at(exiled_);
  erase_at(last_attacker_);
  erase_at(last_attack_tick_);
  // M37-FIX-02: круговой обход диалога не должен после erase попасть в чужого
  // жителя или за конец вектора.
  fix_dialogue_index_after_erase(index);
  treatment_queue_ = medical::TreatmentQueue(showcase_medical_params());
}

// M37-FIX-02: убирает из графа все упоминания id. remove(a, b) трогает только
// ребро и намеренно хранит память, поэтому граф перестраивается через публичный
// API: снимок всех рёбер (top() при лимите 32 возвращает всю исходящую связь) и
// памяти по каждому оставшемуся жителю, затем clear() и повторное заполнение без
// id. Жителей без WorkSystem (kNoEntity) и внешние id, которых нет в
// worker_ids_, граф не содержит: рёбра и память пишутся только по жителям
// (setup_family, ссоры, разговоры). Вызов редкий (изгнание), поэтому O(N*degree)
// перестройка дешевле, чем забытые рёбра.
void NeonDepths::purge_relations_for(EntityId id) {
  if (id == kNoEntity) {
    return;
  }
  struct SavedEdge {
    EntityId from = kNoEntity;
    EntityId to = kNoEntity;
    int opinion = 0;
    std::uint8_t flags = 0;
  };
  struct SavedMemoryRow {
    EntityId from = kNoEntity;
    EntityId to = kNoEntity;
    SocialEvent event = SocialEvent::Talk;
    Tick tick = 0;
    int weight = 0;
  };
  std::vector<SavedEdge> edges;
  std::vector<SavedMemoryRow> memories;
  std::vector<Relationship> row;
  row.reserve(RelationshipGraph::kMaxEdgesPerEntity);
  for (const EntityId from : worker_ids_) {
    if (from == kNoEntity || from == id) {
      continue;
    }
    relations_.top(from, RelationshipGraph::kMaxEdgesPerEntity, row);
    for (const Relationship& edge : row) {
      if (edge.other == id) {
        continue;
      }
      edges.push_back(SavedEdge{from, edge.other, edge.opinion, edge.flags});
    }
    const std::size_t count = relations_.memory_count(from);
    const RelationMemory* entries = relations_.memories(from);
    for (std::size_t m = 0; m < count && entries != nullptr; ++m) {
      const RelationMemory& memory = entries[m];
      if (memory.other == id || memory.weight < 1) {
        continue;
      }
      memories.push_back(
          SavedMemoryRow{from, memory.other, memory.event, memory.tick, memory.weight});
    }
  }
  relations_.clear();
  for (const SavedEdge& edge : edges) {
    (void)relations_.add(edge.from, edge.to, edge.opinion, edge.flags);
  }
  for (const SavedMemoryRow& memory : memories) {
    (void)relations_.record_memory(memory.from, memory.to, memory.event, memory.tick,
                                   memory.weight);
  }
}

// M37-FIX-02: dialogue_index_ — позиция следующего кандидата get_dialogue().
// После erase по index позиции выше сдвигаются на 1; если курсор стоял ровно на
// удалённом жителе, его нужно вернуть в начало (позиция теперь занята следующим).
void NeonDepths::fix_dialogue_index_after_erase(std::size_t index) {
  if (dialogue_index_ > index) {
    --dialogue_index_;
  } else if (dialogue_index_ == index) {
    dialogue_index_ = 0;
  }
  if (residents_.empty() || dialogue_index_ >= residents_.size()) {
    dialogue_index_ = 0;
  }
}

// Применяет новые приговоры трибунала (все дела с last_judged_ до case_count).
// Приговор выносится раз в сутки, поэтому цикл дешёвый. Наказание применяется
// только к жителю-обвиняемому: нападавшие извне (волк, рейдер) не живут в
// колонии, их дело остаётся в журнале, а приговор не переносится на жертву.
void NeonDepths::process_justice_verdicts() {
  const std::uint32_t count = static_cast<std::uint32_t>(justice_.case_count());
  for (std::uint32_t case_id = last_judged_; case_id < count; ++case_id) {
    const CrimeRecord* crime = justice_.crime(case_id);
    const CaseResult* result = justice_.result(case_id);
    if (crime == nullptr || result == nullptr || !result->judged) {
      continue;
    }
    ++sc_verdicts_;
    // Наказание применяется только к обвиняемому-жителю. Нападавшие извне
    // (волк, рейдер) не живут в колонии: их дело фиксируется в журнале, но
    // нельзя переносить приговор на пострадавшего.
    std::size_t target = resident_index_of(crime->accused);
    const bool accused_is_resident = target < residents_.size();
    std::string line = "[neon-depths] суд: ";
    bool exile_target = false;
    switch (result->verdict) {
    case Verdict::Acquit:
      line += "оправдан";
      break;
    case Verdict::Prison: {
      const Tick until =
          clock_.tick + static_cast<Tick>(result->effects.prison_days) * kPrisonTicksPerDay;
      if (target < prison_until_.size()) {
        prison_until_[target] = std::max(prison_until_[target], until);
      }
      line += "тюрьма на " + std::to_string(result->effects.prison_days) + " дн.";
      break;
    }
    case Verdict::Beating: {
      if (target < resident_vitals_.size() && !resident_vitals_[target].dead) {
        ResidentVitals& vitals = resident_vitals_[target];
        DamageEvent event;
        event.target = kNoEntity;
        event.part = 1; // торс: порка не калечит конечности навсегда
        event.type = WoundType::Blunt;
        // Шкала приговора — доля здоровья; 400 Дж на единицу даёт заметные
        // синяки без гарантированной смерти.
        event.energy_j = std::max(1.0f, result->effects.health_damage * 400.0f);
        event.penetration = 0.1f;
        event.from = residents_[target].pos;
        event.tissue_layer = kNoTissueLayer;
        (void)health_system_.apply_damage(vitals.body, vitals.health, event, clock_.tick);
      }
      line += "порка";
      break;
    }
    case Verdict::Exile:
      if (accused_is_resident && target < exiled_.size() && !exiled_[target]) {
        exiled_[target] = true;
        ++sc_exiled_;
        exile_target = true;
      }
      line += "изгнание";
      break;
    case Verdict::Fine: {
      // M37-FIX-02: штраф платит только житель-обвиняемый (target —
      // позиция в residents_). Внешний нападавший (волк/рейдер) или
      // изгнанный/умерший участник штраф не платит: склад за него не трогаем.
      if (!accused_is_resident) {
        line += "штраф (нападавший вне колонии)";
        break;
      }
      const std::uint32_t stones =
          std::clamp<std::uint32_t>(result->effects.fine_value / 120u, 1u, 255u);
      ItemStack taken;
      const bool paid = stockpile_.take(kStoneDefId, static_cast<std::uint16_t>(stones), taken);
      line += paid ? "штраф " + std::to_string(stones) + " камня" : "штраф (склад пуст)";
      break;
    }

    case Verdict::Count:
      break;
    }
    // Мнение обвиняемого: несправедливый приговор добавляет стресс, а
    // оправдание чуть снимает. Граф отношений не трогаем — у приговора нет
    // пары «кто о ком», только мнение о колонии.
    if (target < residents_.size()) {
      apply_family_grief(residents_[target].mood, 0,
                         static_cast<std::int16_t>(-result->effects.opinion_delta));
    }
    line += " (дело ";
    line += std::to_string(case_id);
    line += ", ";
    line += verdict_name(result->verdict);
    line += result->just ? ", справедливо)" : ", несправедливо)";
    if (!accused_is_resident) {
      line += " [нападавший вне колонии]";
    }
    push_log_line(std::move(line));
    if (exile_target) {
      remove_resident_at(target);
      // remove_resident_at сдвигает residents_, поэтому индексы следующих дел
      // уже не совпадают с позициями — приговор применяем к id, а не к
      // сохранённому target; цель изгнания удалена, дальнейшие дела разберём
      // в следующий тик.
      last_judged_ = case_id + 1;
      return;
    }
  }
  last_judged_ = count;
}

// Проход тела и медицины по всем живым жителям. body::HealthSystem —
// единственный владелец Health::blood; medical тикает с advance_blood_loss =
// false (M11-INT-01), поэтому кровь не списывается дважды.
void NeonDepths::step_health() {
  const float dt = 1.0f / static_cast<float>(kTickHz);
  for (std::size_t i = 0; i < resident_vitals_.size(); ++i) {
    ResidentVitals& vitals = resident_vitals_[i];
    if (vitals.dead) {
      continue;
    }
    // M11-INT-06: голод/жажда/недосып. evaluate_need_effects — чистая функция,
    // apply_need_effects списывает кровь/сознание только в критической полосе
    // 0..10. Флаги кешируются для статуса и остановки работ истощённых.
    if (i < resident_effects_.size() && i < residents_.size()) {
      Needs& needs = residents_[i].needs;
      // M19-INT-01: еда по времени. Житель берёт порцию (Hunger < 60 и есть
      // запас), 40 тиков ест и только потом получает +35 к Hunger. Пока ест —
      // вторую порцию не берёт; воду пьёт сразу (как раньше).
      if (i < meal_until_.size()) {
        Tick& meal_until = meal_until_[i];
        if (meal_until != 0) {
          if (clock_.tick >= meal_until) {
            satisfy_need(needs, NeedKind::Hunger, kFoodRationPoints);
            meal_until = 0;
          }
        } else if (need_value(needs, NeedKind::Hunger) < kFeedHungerThreshold &&
                   sc_food_stock_ > 0 && take_food(1) == 1) {
          meal_until = clock_.tick + kMealTicks;
          ++sc_fed_;
          // M33-BAL-01: каждая взятая порция — ровно одна съеденная единица.
          ++sc_food_eaten_;
          ++sc_food_eaten_residents_;
        }
      }
      if (need_value(needs, NeedKind::Thirst) < kDrinkThirstThreshold && sc_water_stock_ > 0) {
        --sc_water_stock_;
        satisfy_need(needs, NeedKind::Thirst, kWaterRationPoints);
        ++sc_watered_;
        ++sc_water_drunk_;
      }
      const NeedEffects effects = evaluate_need_effects(needs, residents_[i].mood);
      resident_effects_[i] = effects;
      apply_need_effects(vitals.health, effects, dt);
      // M33-BAL-01: критический голод (полоса 0..10) виден в журнале, но не
      // чаще раза в игровые сутки — иначе event_log забился бы одним сообщением
      // на каждом тике голодающей колонии.
      if (need_value(needs, NeedKind::Hunger) <= kNeedEffectCritical &&
          clock_.tick >= next_hunger_log_tick_) {
        std::int64_t in_critical = 0;
        for (const Resident& resident : residents_) {
          if (need_value(resident.needs, NeedKind::Hunger) <= kNeedEffectCritical) {
            ++in_critical;
          }
        }
        std::string note = "[neon-depths] голод: ";
        note += std::to_string(in_critical);
        note += " жителей в критической полосе, food=";
        note += std::to_string(sc_food_stock_);
        event_log_.push_back(std::move(note));
        if (event_log_.size() > 5) {
          event_log_.erase(event_log_.begin());
        }
        next_hunger_log_tick_ = clock_.tick + kHungerLogTicks;
      }
    }
    health_system_.tick(vitals.body, vitals.health, dt);
    medical_system_.tick(vitals.body, vitals.health, dt);
    // M32-INT-02: раненый попадает в очередь лечения по триажу. Врач витрины
    // имеет постоянный навык 0.6 (см. kShowcaseDoctorSkill01).
    enqueue_wounded(i);
    // Медик витрины раз в 10 с бинтует самую кровоточащую рану: так лечение
    // видно в sc_treated, а не только в затухании bleeding.
    if (clock_.tick % kMedicIntervalTicks == 0u) {
      const std::size_t wound = worst_bleeding_wound(vitals.health);
      if (wound != medical::kNoWoundIndex) {
        const medical::TreatmentOutcome care = medical_system_.bandage(vitals.health, wound);
        if (care.applied) {
          ++sc_treated_;
        }
      }
    }
  }
  // Очередь продвигается один раз за тик: голова — самый срочный пациент.
  treatment_queue_.tick(dt, kShowcaseDoctorSkill01);
}

// Простой урон рейда: раз в kRaidStrikeCooldownTicks тиков рейдер бьёт
// ближайшего живого жителя в радиусе kRaidReachTiles. Никакой боёвки, цели и
// часть выбираются детерминированно, поэтому демо воспроизводится по тику.
// M37-FIX-01: удар не проходит через стену (raid_line_blocked); стена, дверь и
// пр. не мешают движению — только kTileTypeWall блокирует линию.
// M38-COMBAT-01: после удара рейдера живой житель вплотную (dist <= 1) бьёт
// его сам — не больше одного защитника на рейдера за тик. Рейдер с health <= 0
// удаляется из raiders_ вместе со своим здоровьем и даёт колонии добычу.
void NeonDepths::step_raid_damage() {
  if (!raid_active_ || raiders_.empty() || resident_vitals_.size() != residents_.size() ||
      raider_health_.size() != raiders_.size()) {
    return;
  }
  // Только конечности: голова/торс/органы не выбираются, чтобы витрина
  // показывала раны и лечение, а не мгновенную гибель от повреждения органов.
  const BodyPartId strike_parts[6] = {3, 4, 5, 6, 7, 8};
  for (std::size_t i = 0; i < raiders_.size(); ++i) {
    // --- удар рейдера по ближайшему живому жителю --------------------------
    if ((clock_.tick + static_cast<Tick>(i) * 7u) % kRaidStrikeCooldownTicks == 0u) {
      const Vec3i& from = raiders_[i].pos;
      std::size_t target = resident_vitals_.size();
      int best_distance = kRaidReachTiles + 1;
      for (std::size_t j = 0; j < residents_.size(); ++j) {
        if (resident_vitals_[j].dead) {
          continue;
        }
        const Vec3i& pos = residents_[j].pos;
        int dx = static_cast<int>(pos.x) - static_cast<int>(from.x);
        int dy = static_cast<int>(pos.y) - static_cast<int>(from.y);
        dx = dx < 0 ? -dx : dx;
        dy = dy < 0 ? -dy : dy;
        const int distance = dx > dy ? dx : dy;
        if (distance < best_distance) {
          best_distance = distance;
          target = j;
        }
      }
      // M37-FIX-01: удар не проходит через стену. Линия рейдер→житель строится
      // по тайлам (raid_line_blocked): стена на промежуточном тайле отменяет
      // удар, пол/двери/пустота — нет. Проверяем именно после выбора цели,
      // чтобы рейдер не «перепрыгивал» на дальнего жителя через стену.
      if (target != resident_vitals_.size() && best_distance <= kRaidReachTiles &&
          !raid_line_blocked(from, residents_[target].pos)) {
        ResidentVitals& vitals = resident_vitals_[target];
        DamageEvent event;
        event.target = kNoEntity;
        event.part =
            strike_parts[(static_cast<std::size_t>(clock_.tick / kRaidStrikeCooldownTicks) + i) %
                         6u];
        event.type = ((clock_.tick / kRaidStrikeCooldownTicks) + i) % 3u == 0u ? WoundType::Blunt
                                                                               : WoundType::Cut;
        event.energy_j = kRaidStrikeEnergyJ;
        event.penetration = kRaidStrikePenetration;
        event.from = from;
        event.tissue_layer = kNoTissueLayer; // слой выводит сама health-система
        const body::DamageOutcome outcome =
            health_system_.apply_damage(vitals.body, vitals.health, event, clock_.tick);
        if (outcome.applied) {
          // M32-INT-02: удар рейдера — тоже дело об нападении (урон 0.5).
          const EntityId attacker =
              static_cast<EntityId>(0x50000000u + static_cast<std::uint32_t>(i));
          // M34-INT-01: жертва запоминает нападавшего — смерть в пределах
          // kMurderWindowTicks превратит удар в дело Murder.
          if (target < last_attacker_.size() && target < last_attack_tick_.size()) {
            last_attacker_[target] = attacker;
            last_attack_tick_[target] = clock_.tick;
          }
          report_assault(attacker, target, 0.5f, kJusticeAssaultCooldownTicks);
        }
      }
    }

    // --- M38-COMBAT-01: ответный удар жителей -----------------------------
    // Один защитник за тик: ближайший живой житель вплотную к рейдеру.
    // Мертвец рядом не защищает (тело остаётся на тайле, но не дерётся).
    std::size_t defender = residents_.size();
    int best_defender_distance = kRaiderRetaliateRangeTiles + 1;
    for (std::size_t j = 0; j < residents_.size(); ++j) {
      if (resident_vitals_[j].dead) {
        continue;
      }
      const Vec3i& pos = residents_[j].pos;
      int dx = static_cast<int>(pos.x) - static_cast<int>(raiders_[i].pos.x);
      int dy = static_cast<int>(pos.y) - static_cast<int>(raiders_[i].pos.y);
      dx = dx < 0 ? -dx : dx;
      dy = dy < 0 ? -dy : dy;
      const int distance = dx > dy ? dx : dy;
      if (distance < best_defender_distance) {
        best_defender_distance = distance;
        defender = j;
      }
    }
    if (defender != residents_.size() && best_defender_distance <= kRaiderRetaliateRangeTiles) {
      raider_health_[i] -= kRaiderRetaliateDamage;
    }
  }

  // --- M38-COMBAT-01: убитые рейдеры выпадают из набега --------------------
  // Проход «чтение → запись» держит raiders_ и raider_health_ синхронными:
  // выжившие сдвигаются к началу, мёртвые считаются в sc_raiders_killed_ и
  // оставляют добычу (5 камня на склад, 5 еды в запас, clamp kFoodCap).
  std::size_t kept = 0;
  for (std::size_t read = 0; read < raiders_.size(); ++read) {
    if (raider_health_[read] > 0.0f) {
      if (kept != read) {
        raiders_[kept] = raiders_[read];
        raider_health_[kept] = raider_health_[read];
      }
      ++kept;
      continue;
    }
    ++sc_raiders_killed_;
    stockpile_add(kStoneDefId, kRaiderLootStone);
    const std::int64_t loot_food = add_food(FoodBucket::Stored, kRaiderLootFood);
    sc_food_external_ += loot_food;
    push_log_line("рейдер убит: +5 камня, +5 еды");
  }
  raiders_.resize(kept);
  raider_health_.resize(kept);
}

// Смерть фиксируется один раз: тело и медицина считают её от Body+Health, а
// флага «мёртв» в контрактном Health нет.
void NeonDepths::update_deaths() {
  for (std::size_t i = 0; i < resident_vitals_.size(); ++i) {
    ResidentVitals& vitals = resident_vitals_[i];
    if (vitals.dead) {
      continue;
    }
    const body::DeathCause body_cause = health_system_.death_cause(vitals.body, vitals.health);
    const medical::DeathCause medical_cause =
        medical_system_.death_cause(vitals.body, vitals.health);
    const bool by_body = body_cause != body::DeathCause::None;
    if (!by_body && medical_cause == medical::DeathCause::None) {
      continue;
    }
    vitals.dead = true;
    vitals.death_tick = clock_.tick;
    ++sc_deaths_;
    // M32-INT-02: мёртвого пациента очередь больше не лечит.
    if (i < worker_ids_.size() && worker_ids_[i] != kNoEntity) {
      (void)treatment_queue_.cancel(worker_ids_[i]);
    }
    // M34-INT-01: смерть в пределах kMurderWindowTicks после последнего
    // нападения — убийство. Дело уходит в JusticeSystem как Murder (жертва
    // мертва, damage = 1.0) со свидетелями рядом; судит его обычный трибунал,
    // а приговор к внешнему нападавшему (волк/рейдер) не применяется —
    // process_justice_verdicts() наказывает только жителя-обвиняемого.
    if (i < last_attack_tick_.size() && i < last_attacker_.size() && last_attack_tick_[i] != 0 &&
        clock_.tick - last_attack_tick_[i] <= kMurderWindowTicks && i < worker_ids_.size() &&
        worker_ids_[i] != kNoEntity) {
      // M37-FIX-02: обвиняемый не может быть свидетелем по своему делу —
      // is_valid_crime отверг бы такую запись, и убийство молча не заводилось
      // бы (как было с report_assault до M36-INT-01).
      std::vector<EntityId> witnesses = nearby_witnesses(i, kJusticeMaxWitnesses);
      witnesses.erase(std::remove(witnesses.begin(), witnesses.end(), last_attacker_[i]),
                      witnesses.end());
      const CaseId murder_case = justice_.report_murder(last_attacker_[i], worker_ids_[i],
                                                        std::move(witnesses), {}, clock_.tick);

      if (murder_case != JusticeSystem::kNoCase) {
        ++sc_murders_;
        push_log_line("[neon-depths] убийство: житель " + std::to_string(i) + ", дело #" +
                      std::to_string(murder_case));
      }
    }
    // M19-INT-01: могила в MemorialSystem. Причина: голод/жажда → Starvation,
    // сепсис → Illness, остальное (рейд, волки, шок) → Violence.
    Grave grave;
    grave.deceased = i < worker_ids_.size() ? worker_ids_[i] : kNoEntity;
    grave.name = "житель " + std::to_string(i);
    grave.year = clock_.year;
    grave.site = 0;
    const bool starving = i < resident_effects_.size() &&
                          (resident_effects_[i].starving || resident_effects_[i].dehydrated);
    if (starving) {
      grave.cause = GraveCause::Starvation;
    } else if (!by_body && medical_cause == medical::DeathCause::Sepsis) {
      grave.cause = GraveCause::Illness;
    } else if (by_body || medical_cause != medical::DeathCause::None) {
      grave.cause = GraveCause::Violence;
    } else {
      grave.cause = GraveCause::Unknown;
    }
    if (memorial_.add_grave(grave) != kNoGrave) {
      ++sc_graves_;
    }
    // M22-INT-01: смерть в семье — распускаем брак, дети остаются сиротами,
    // дельты горя применяем к Mood пережившего супруга и детей.
    if (i < worker_ids_.size() && worker_ids_[i] != kNoEntity) {
      const EntityId dead_id = worker_ids_[i];
      const FamilyDeath grief = family_.on_death(dead_id);
      if (grief.had_spouse) {
        apply_family_grief_to(grief.spouse, grief.spouse_mood_delta, grief.spouse_stress_delta);
      }
      if (grief.orphaned_children > 0) {
        for (const Child& child : family_.children()) {
          if ((child.mother == dead_id || child.father == dead_id) && child.id != dead_id) {
            apply_family_grief_to(child.id, grief.child_mood_delta, grief.child_stress_delta);
          }
        }
      }
    }
    std::string line = "[neon-depths] resident " + std::to_string(i) + " died at tick " +
                       std::to_string(clock_.tick) + " (";
    line += by_body ? death_cause_name(body_cause) : medical_death_cause_name(medical_cause);
    line += ")";
    godot::UtilityFunctions::print(to_godot_string(line));
    // Последняя смерть видна в event_log_ (доска событий) и в io-строке.
    event_log_.push_back("[neon-depths] " + grave.name +
                         " умер: " + nd::death_cause_name(grave.cause));
    if (event_log_.size() > 5) {
      event_log_.erase(event_log_.begin());
    }
    set_io_message(grave.name + " умер (" + nd::death_cause_name(grave.cause) + ")");
  }
}

// История-lite поверх свежей глобальной карты 128x128. Карта строится один
// раз, и уже размеченную (faction/site_flags) карту генератор не перезаписывает
// — поэтому повторный generate() на том же WorldMap безопасен.
void NeonDepths::generate_history() {
  WorldGenConfig world_config;
  world_config.size = kHistoryMapSize;
  world_config.seed = seed_;
  GeneratedWorld generated = WorldGenerator(world_config).generate();
  history_map_ = std::move(generated.map);

  HistoryConfig history_config;
  history_config.seed = seed_;
  history_config.years = kDefaultHistoryYears;
  history_config.faction_count = kDefaultHistoryFactions;
  history_ = HistoryGenerator(history_config).generate(history_map_);
  history_years_ = history_config.years;

  // M11-INT-07: легенды-lite строятся из готовой истории тем же seed. Класс
  // без состояния: повторный build() даёт тот же результат.
  LegendsConfig legends_config;
  legends_config.seed = seed_;
  legends_ = LegendsGenerator(legends_config).build(history_);
}

// Караваны витрины: 1–2 штуки и один контракт на старте. Дальше торговлю
// двигает advance_day ровно при смене игровых суток.
void NeonDepths::setup_trade() {
  trade_system_ = trade::TradeSystem{};
  trade_system_.set_seed(seed_);
  trade_days_ = 0;

  const int mid_y = static_cast<int>(world_.size.y) / 2;
  const int last_x = std::max<int>(0, static_cast<int>(world_.size.x) - 1);
  trade::TradeRoute route;
  route.origin_post = 1;
  route.destination_post = 2;
  route.distance = 8;
  route.days = 1;
  route.origin = Vec3i{0, static_cast<std::int16_t>(mid_y), 0};
  route.destination = Vec3i{static_cast<std::int16_t>(last_x), static_cast<std::int16_t>(mid_y), 0};
  trade_system_.spawn_caravan(trade::CaravanKind::Pack, 1, route, clock_.tick);

  trade::TradeRoute freight = route;
  freight.origin_post = 2;
  freight.destination_post = 1;
  freight.days = 2;
  freight.origin = route.destination;
  freight.destination = route.origin;
  trade_system_.spawn_caravan(trade::CaravanKind::Freight, 2, freight, clock_.tick);

  trade::TradeContract contract;
  contract.kind = ContractKind::Delivery;
  contract.faction = 1;
  contract.deadline = clock_.tick + 5u * static_cast<Tick>(trade::kTradeTicksPerDay);
  contract.required = 4;
  contract.reward.def = 1;
  contract.reward.material = 1;
  contract.reward.count = 2;
  trade_system_.add_contract(contract);
  // M38-TRADE-01: стартовые Departed не являются новостью для колонии — их
  // выплат нет, а курсор сразу за ними. Так и load(), который пересоздаёт
  // систему через setup_trade(), не начислит старые события повторно.
  trade_event_cursor_ = trade_system_.events().size();
}

// M38-TRADE-01: разбор новых событий торговли в дневной ветке. Курсор
// гарантирует, что событие начисляется один раз (повторная обработка
// невозможна). Arrived/Trading привозят еду и камень, Robbed отнимает запас;
// остальные виды (Departed/Leaving/Gone/Delayed/Rerouted/Contract*) не меняют
// ресурсы и не пишутся в журнал, иначе пять строк event_log_ вытеснялись бы
// рутиной караванов.
void NeonDepths::process_trade_events() {
  const std::vector<trade::TradeEvent>& events = trade_system_.events();
  if (trade_event_cursor_ > events.size()) {
    // События очистили (clear_events) — начинаем с начала, чтобы не выйти за
    // границу вектора.
    trade_event_cursor_ = events.size();
  }
  for (std::size_t i = trade_event_cursor_; i < events.size(); ++i) {
    const trade::TradeEvent& event = events[i];
    switch (event.kind) {
    case trade::TradeEventKind::Arrived:
    case trade::TradeEventKind::Trading: {
      const std::int64_t caravan_food = add_food(FoodBucket::Stored, kTradeFoodPerCaravan);
      sc_food_external_ += caravan_food;
      stockpile_add(kStoneDefId, kTradeStonePerCaravan);
      ++sc_caravans_;
      sc_trade_food_ += caravan_food;
      sc_trade_stone_ += static_cast<std::int64_t>(kTradeStonePerCaravan);
      push_log_line("караван: +40 еды, +20 камня");
      break;
    }
    case trade::TradeEventKind::Robbed: {
      (void)take_food(kTradeRobbedFood);
      // take атомарен и требует полной суммы: списываем столько, сколько есть
      // на складе (clamp по остатку), чтобы ограбление не теряло событие.
      const std::uint32_t available = stockpile_.count_of(kStoneDefId);
      const std::uint16_t stones =
          static_cast<std::uint16_t>(std::min<std::uint32_t>(kTradeRobbedStone, available));
      if (stones > 0) {
        ItemStack taken;
        (void)stockpile_.take(kStoneDefId, stones, taken);
      }
      push_log_line("караван ограблен");
      break;
    }
    default:
      // Departed/Leaving/Gone/Delayed/Rerouted/Contract*: ресурсы не меняются,
      // статистика и журнал — только у значимых событий выше.
      break;
    }
  }
  trade_event_cursor_ = events.size();
}

// Единая точка сброса полей M11-INT-01. Формат sidecar не менялся: тела,
// раны и счётчики смертей/лечения в него не входят, поэтому load() (и новый
// rebuild) строят их заново от загруженного мира и seed.
void NeonDepths::reset_extra_systems() {
  sc_deaths_ = 0;
  sc_treated_ = 0;
  sc_migrants_ = 0;
  sc_stock_ore_ = 0;
  sc_stock_bars_ = 0;
  sc_bars_smelted_ = 0;
  sc_smelt_waste_ = 0;
  // M11-INT-07: свежая колония начинает со стартовых запасов еды/воды.
  // M47-LOOP-01: запасы задаёт пресет сложности (D-008). M47-MAIN-BALANCE:
  // еда старта — ведро stored (fresh = 0), вода — отдельный запас.
  const DifficultyPreset& preset = difficulty_preset();
  reset_food_storage(preset.food, 0);
  sc_water_stock_ = std::clamp<std::int64_t>(preset.water, 0, kWaterCap);
  sc_fed_ = 0;
  sc_watered_ = 0;
  reset_player_progress_counters();
  reset_tutorial_state();
  // M33-BAL-01: счётчики производства/потребления — статистика сессии.
  sc_food_produced_ = 0;
  sc_food_eaten_ = 0;
  sc_food_spoiled_ = 0;
  sc_food_wasted_ = 0;
  sc_food_external_ = 0;
  sc_food_eaten_residents_ = 0;
  sc_herd_feed_ = 0;
  sc_herd_feed_per_day_ = 0;
  sc_herd_covered_ = 0;
  sc_water_produced_ = 0;
  sc_water_wasted_ = 0;
  sc_water_drunk_ = 0;
  // M47-MAIN-BALANCE: EMA и причина гейта — транзиентны; новый мир/load
  // начинает прогрев заново (3 суток миграция закрыта).
  harvest_ema_.reset();
  animal_food_ema_.reset();
  sc_migration_gate_reason_.clear();
  // M34-INT-01: продукция животных — статистика сессии (sc_murders_ сбрасывает
  // reset_justice_systems() ниже).
  sc_milk_ = 0;
  sc_eggs_ = 0;
  sc_animal_births_ = 0;
  // M42-INT-01: выпас и содержание культуры — сессионная статистика (v13 не
  // менялся); новая сессия/сброс начинают с нуля.
  sc_grazed_ = 0;
  sc_culture_upkeep_ = 0.0;
  sc_culture_upkeep_debt_ = 0;
  sc_culture_opened_ = 0;
  sc_culture_closed_ = 0;
  last_closed_venue_ = kNoVenue;
  culture_upkeep_due_ = false;
  // M40-LABOR-01: раскладка труда — статистика сессии; до первой смены суток
  // доли полные (нечего обслуживать), иначе старт показывал бы 0.
  sc_farmers_ = 0;
  sc_herders_ = 0;
  sc_farmers_needed_ = 0;
  sc_herders_needed_ = 0;
  sc_farm_factor_ = 1.0;
  sc_labor_factor_ = 1.0;
  // M38-TRADE-01: торговые счётчики — статистика сессии; курсор событий
  // переставит setup_trade() на конец стартовых событий.
  sc_caravans_ = 0;
  sc_trade_food_ = 0;
  sc_trade_stone_ = 0;
  // M38-COMBAT-01: бой рейда — статистика сессии (в v13 не входит); здоровье
  // рейдеров пересоздаётся параллельно raiders_ (пусто — после clear в load).
  sc_raiders_killed_ = 0;
  raider_health_.assign(raiders_.size(), kRaiderMaxHealth);
  last_day_farm_harvest_ = 0;
  last_day_animal_food_ = 0;
  next_hunger_log_tick_ = 0;
  init_vitals();
  // M32-INT-02: дела/приговоры/очередь лечения в sidecar не входят.
  reset_justice_systems();
  generate_history();
  setup_trade();
  // M13-INT-01: погода и генератор событий стартуют от того же seed.
  setup_weather();
  // M47-MAIN-FIRE: огонь стартует с тем же миром/погодой и чистым состоянием.
  setup_fire();
  // M15-INT-01: склад камня/дерева тоже начинается со стартовых запасов.
  setup_stockpile();
  // M19-INT-01: могильник очищается вместе с населением.
  memorial_.clear();
  sc_graves_ = 0;
  // M22-INT-01: граф отношений и семьи — заново (worker_ids_ уже созданы).
  setup_family();
  // M27-INT-01/M31-INT-01: грядки и их культуры строятся заново вместе с миром.
  farms_.clear();
  crops_.clear();
  // M25-INT-01/M47-LOOP-01: цели и обучение сбрасываются и проверяются на
  // стартовом состоянии (после очистки грядок, иначе цель farm увидела бы
  // прошлый мир).
  setup_milestones();
  evaluate_milestones();
}

// --- M11-INT-03: энергосеть, добыча, конвейер -----------------------------

// Пересоздаёт power/mining/belts от текущего мира. Зовётся из rebuild_world()
// (после normalize_tiles) и из load() (после загрузки тайлов), поэтому все
// системы всегда соответствуют миру, а не прошлой сессии. Контракты
// include/contracts/industry.hpp не меняются: узлы сети живут компонентами
// PowerNode в power_registry_, потребители — сущности с Machine.
void NeonDepths::setup_industry() {
  // Сначала гасим старые системы и чистим реестр сети: PowerSystem держит
  // указатель на registry, поэтому порядок «reset -> clear -> create» важен.
  power_system_.reset();
  mining_system_.reset();
  belts_.reset();
  power_registry_.clear();
  sc_smelters_ = 0;
  smelter_placed_ = false;

  if (world_.size.x <= 0 || world_.size.y <= 0 || world_.size.z <= 0) {
    return;
  }

  const int cx = static_cast<int>(world_.size.x) / 2;
  const int cy = static_cast<int>(world_.size.y) / 2;
  const int surface = static_cast<int>(site_surface_z(params_));

  // --- энергосеть: генератор + батарея, три станка-потребителя -------------
  // Узлы ставим на маркеры 'G' и 'B' витрины (cx+2/cx+4), потребителей — на
  // 'A'/'R'/'M' (cx-4..cx). Расстояние до ближайшего узла <= 6 тайлов, иначе
  // потребитель не привяжется к сети и останется без питания.
  power_system_ = std::make_unique<PowerSystem>(power_registry_);

  const auto add_node = [this](PowerNodeKind kind, Vec3i pos, float capacity_j, float max_charge_w,
                               float max_discharge_w, float charge_j) {
    const EntityId entity = power_registry_.create();
    PowerNode node;
    node.kind = kind;
    node.pos = pos;
    node.capacity_j = capacity_j;
    node.max_charge_w = max_charge_w;
    node.max_discharge_w = max_discharge_w;
    node.charge_j = charge_j;
    node.priority = 2;
    power_registry_.emplace<PowerNode>(entity, node);
    power_system_->grid().add_node(entity);
  };
  add_node(PowerNodeKind::Generator,
           Vec3i{static_cast<std::int16_t>(cx + 2), static_cast<std::int16_t>(cy - 4),
                 static_cast<std::int16_t>(surface)},
           0.0f, 0.0f, kShowcaseGeneratorW, 0.0f);
  add_node(PowerNodeKind::Battery,
           Vec3i{static_cast<std::int16_t>(cx + 4), static_cast<std::int16_t>(cy - 4),
                 static_cast<std::int16_t>(surface)},
           kShowcaseBatteryCapacityJ, kShowcaseBatteryChargeW, kShowcaseBatteryChargeW,
           kShowcaseBatteryStartJ);

  struct ConsumerSpec {
    int dx;
    float draw_w;
  };
  const ConsumerSpec consumers[3] = {{-4, 600.0f}, {-2, 400.0f}, {0, 200.0f}};
  for (const ConsumerSpec& spec : consumers) {
    const EntityId entity = power_registry_.create();
    Machine machine;
    machine.def = kShowcaseOreItem; // витрине важен только power_draw_w
    machine.power_draw_w = spec.draw_w;
    machine.state = 0;
    power_registry_.emplace<Machine>(entity, std::move(machine));
    power_system_->add_machine(entity,
                               Vec3i{static_cast<std::int16_t>(cx + spec.dx),
                                     static_cast<std::int16_t>(cy - 4),
                                     static_cast<std::int16_t>(surface)},
                               2);
  }
  // Прогрев отчёта: без шага 4 Гц get_status() и лог старта показывали бы нули.
  power_system_->step();

  // --- добыча: две буровые на руде и насос на воде -------------------------
  // Тайлы ищем по материалу/жидкости (normalize_tiles меняет только Tile::type,
  // material и liquid остаются), поэтому поиск работает и для загруженного
  // мира. Первый проход пропускает карман работ setup_work: если жители
  // выроют тайл под машиной, она встанет (validate -> exhausted).
  const auto collect_resource_tiles = [&](bool ore, std::size_t limit, std::vector<Vec3i>& out) {
    out.clear();
    for (int pass = 0; pass < 2 && out.size() < limit; ++pass) {
      for (int z = 0; z < world_.size.z && out.size() < limit; ++z) {
        for (int y = 0; y < world_.size.y && out.size() < limit; ++y) {
          for (int x = 0; x < world_.size.x && out.size() < limit; ++x) {
            const Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                            static_cast<std::int16_t>(z)};
            const Tile& tile = world_.at(pos);
            if (ore) {
              if (tile.material == 0) {
                continue;
              }
              // Тайл с жидкостью mining распознает как воду/нефть, а не руду.
              if (tile.liquid != 0 && tile.liquid_level > 0) {
                continue;
              }
            } else if (tile.liquid == 0 || tile.liquid_level == 0) {
              continue;
            }
            if (pass == 0) {
              const int dx = x > cx ? x - cx : cx - x;
              const int dy = y > cy ? y - cy : cy - y;
              if (dx <= 12 && dy <= 12 && z >= surface - 2) {
                continue;
              }
            }
            out.push_back(pos);
          }
        }
      }
    }
  };

  mining::MiningSpec spec;
  spec.ore_item = kShowcaseOreItem;
  spec.output_material = kShowcaseOreMaterial;
  spec.solid_rate_per_s = kShowcaseSolidRatePerS;
  spec.fluid_rate_l_per_s = kShowcaseFluidRatePerS;
  spec.vein_reserve = kShowcaseVeinReserve;
  spec.power_draw_w = kShowcaseMiningPowerW;
  spec.priority = 2;

  mining_system_ = std::make_unique<mining::MiningSystem>(world_);
  std::vector<Vec3i> ore_tiles;
  collect_resource_tiles(true, 2, ore_tiles);
  for (const Vec3i& pos : ore_tiles) {
    mining::MiningSpec drill = spec;
    drill.kind = mining::MiningKind::Drill;
    const std::uint32_t index = mining_system_->add_machine(pos, drill);
    // Питание выставляет зона power; в витрине буровые питаются от сети
    // напрямую, поэтому флаг ставится сразу.
    mining_system_->set_powered(index, true);
  }
  std::vector<Vec3i> water_tiles;
  collect_resource_tiles(false, 1, water_tiles);
  for (const Vec3i& pos : water_tiles) {
    mining::MiningSpec pump = spec;
    pump.kind = mining::MiningKind::Pump;
    const std::uint32_t index = mining_system_->add_machine(pos, pump);
    mining_system_->set_powered(index, true);
  }

  // --- конвейер ------------------------------------------------------------
  // Один сегмент вдоль ряда '=' витрины (build_showcase: cx-6..cx+6, cy+2):
  // данные важнее глифов, поэтому длина сегмента — контрактные 16 тайлов.
  belts_ = std::make_unique<belts::BeltSystem>(kBeltSegmentCapacity);
  BeltSegment segment;
  segment.start = Vec3i{static_cast<std::int16_t>(cx - 6), static_cast<std::int16_t>(cy + 2),
                        static_cast<std::int16_t>(surface)};
  segment.length = kBeltSegmentLength;
  segment.direction = 0; // +x
  belts_->add_segment(segment);

  // --- приёмник ленты: плавильня сразу за концом сегмента -------------------
  // Логическая сущность витрины: позиция нужна только для оверлея и отчёта,
  // системы belts она не касается — предметы снимает sink_belt_output().
  smelter_pos_ = Vec3i{static_cast<std::int16_t>(segment.start.x + kBeltSegmentLength),
                       segment.start.y, segment.start.z};
  smelter_placed_ = true;
  sc_smelters_ = 1;
}

// Раз в kIndustryFeedTicks тиков готовый выход буровых уезжает на ленту.
// Порядок важен: сначала проверяется свободный входной слот, и только потом
// take_item_output снимает предмет с машины. Заполненная лента добычу не
// теряет — она ждёт в pending_items машины до следующего окна.
void NeonDepths::feed_belt_from_mining() {
  if (!mining_system_ || !belts_) {
    return;
  }
  BeltSegment* segment = belts_->segment(0);
  if (segment == nullptr) {
    return;
  }
  const bool belt_ready = belts::segment_slots(*segment) > 0 && !belts::occupied(segment->slots[0]);
  // Склад без ограничения стеков (setup_stockpile): add всегда принимает стек.
  const bool stock_ready =
      stockpile_.max_stacks() == 0 || stockpile_.stack_count() < stockpile_.max_stacks();
  for (std::size_t i = 0; i < mining_system_->machine_count(); ++i) {
    const auto index = static_cast<std::uint32_t>(i);
    const mining::MiningSystem::Machine* machine = mining_system_->machine(index);
    if (machine == nullptr || !mining::is_solid_resource(machine->state.resource)) {
      continue; // насосы дают литры, на ленту идут только твёрдые предметы
    }
    // M16-INT-01: часть добычи идёт на склад (стройка), часть — на ленту.
    // Окно подачи — каждые kIndustryFeedTicks (20) тиков, поэтому «тик % 2»
    // внутри окна всегда чётный; чередуем детерминированно по (окно + машина),
    // и всегда уходим на склад, если вход ленты занят.
    const std::uint64_t feed_window = clock_.tick / kIndustryFeedTicks;
    const bool to_stock = stock_ready && (((feed_window + i) % 2u == 0u) || !belt_ready);
    if (!to_stock && !belt_ready) {
      return; // некуда: пробка, предмет остаётся у машины (pending_items)
    }
    ItemStack stack;
    if (!mining_system_->take_item_output(index, stack)) {
      continue;
    }
    if (to_stock) {
      // При max_stacks == 0 (см. setup_stockpile) add не может отказать: стек
      // либо вливается в существующий, либо ложится новым.
      (void)stockpile_.add(stack);
      continue;
    }
    // Входной слот проверен выше, поэтому перенос успешен. Возврат смотрим
    // явно: если инвариант когда-нибудь сломается, это будет видно в отладке.
    (void)belts::insert_front(*segment, stack);
  }
}

// Приёмник ленты (M11-INT-04): снимает один стек с КОНЦА сегмента. Руда идёт
// на склад плавильни, всё остальное считается браком (счётчик), потерь нет:
// take_front очищает слот только при успешном изъятии. В отличие от вставки,
// приёмник стоит физически за последним тайлом, поэтому берёт предмет только
// когда тот реально доехал до последнего слота — иначе он «телепортировал» бы
// предметы с входа и лента была бы всегда пустой.
void NeonDepths::sink_belt_output() {
  if (!belts_) {
    return;
  }
  BeltSegment* segment = belts_->segment(0);
  if (segment == nullptr) {
    return;
  }
  const int slots = belts::segment_slots(*segment);
  const int front = belts::front_index(*segment);
  if (slots <= 0 || front != slots - 1) {
    return; // на конце пусто: предметы ещё в пути
  }
  ItemStack stack;
  if (!belts::take_front(*segment, stack)) {
    return;
  }
  if (stack.def == kShowcaseOreItem) {
    sc_stock_ore_ += stack.count;
  } else {
    sc_smelt_waste_ += stack.count;
  }
  // stats() обновляется в тике до изъятия; пересчёт держит sc_belt_items честным.
  belts_->recount();
}

// Плавка: один слиток за kSmeltIntervalTicks тиков, пока на складе есть руда.
// Детерминированно и без потерь — каждая единица руды даёт ровно один слиток.
void NeonDepths::smelt_step() {
  if (sc_smelters_ <= 0 || sc_stock_ore_ <= 0) {
    return;
  }
  if (clock_.tick % kSmeltIntervalTicks != 0u) {
    return;
  }
  --sc_stock_ore_;
  ++sc_stock_bars_;
  ++sc_bars_smelted_;
}

void NeonDepths::reset_scene_counters() {
  sc_ore_ = 0;
  sc_water_ = 0;
  sc_ruins_ = 0;
  sc_loot_ = 0;
  sc_power_ = 0;
  sc_machines_ = 0;
  sc_belts_ = 0;
}

void NeonDepths::add_prop(int x, int y, int z, char glyph, DfColor fg, std::string label) {
  props_.push_back(DemoProp{Vec3i{static_cast<std::int16_t>(std::clamp(x, 0, world_.size.x - 1)),
                                  static_cast<std::int16_t>(std::clamp(y, 0, world_.size.y - 1)),
                                  static_cast<std::int16_t>(std::clamp(z, 0, world_.size.z - 1))},
                            glyph, fg, std::move(label)});
}

void NeonDepths::build_showcase(const RuinsLayout& ruins) {
  props_.clear();
  reset_scene_counters();
  if (world_.size.x <= 0 || world_.size.y <= 0 || world_.size.z <= 0) {
    return;
  }

  const int cx = static_cast<int>(world_.size.x) / 2;
  const int cy = static_cast<int>(world_.size.y) / 2;
  const int surface = static_cast<int>(site_surface_z(params_));

  // Колония в центре поверхности: машины, питание, жидкости, лампа, ящик и
  // башня. Машины — Yellow, питание — Yellow (в палитре DF нет LightYellow,
  // самый яркий жёлтый и есть Yellow), жидкости — LightBlue.
  add_prop(cx - 6, cy - 4, surface, 'S', DfColor::Yellow, "smelter");
  add_prop(cx - 4, cy - 4, surface, 'A', DfColor::Yellow, "assembler");
  add_prop(cx - 2, cy - 4, surface, 'R', DfColor::Yellow, "refinery");
  add_prop(cx, cy - 4, surface, 'M', DfColor::Yellow, "mill");
  add_prop(cx + 2, cy - 4, surface, 'G', DfColor::Yellow, "generator");
  add_prop(cx + 4, cy - 4, surface, 'B', DfColor::Yellow, "battery");
  add_prop(cx + 6, cy - 4, surface, 'T', DfColor::LightRed, "turret");
  add_prop(cx - 6, cy - 2, surface, 'P', DfColor::LightBlue, "pipe");
  add_prop(cx - 4, cy - 2, surface, 'O', DfColor::LightBlue, "tank");
  add_prop(cx - 2, cy - 2, surface, 'L', DfColor::White, "lamp");
  add_prop(cx, cy - 2, surface, 'C', DfColor::Brown, "crate");
  sc_machines_ = 7; // S/A/R/M/G/B/T

  // Ряд конвейеров.
  for (int x = cx - 6; x <= cx + 6; ++x) {
    add_prop(x, cy + 2, surface, '=', DfColor::Brown, "belt");
    ++sc_belts_;
  }

  // Караван у одного края поверхности; рейдеры — у другого (place_raiders).
  add_prop(3, cy, surface, 'V', DfColor::Cyan, "caravan");

  // Руины: лут, узлы питания и точки спавна ИИ берём из RuinsLayout, поэтому
  // маркеры стоят ровно на вырезанных тайлах, а не «на глаз».
  sc_ruins_ = static_cast<int>(ruins.rooms.size());
  for (const Vec3i& p : ruins.loot) {
    add_prop(p.x, p.y, p.z, '?', DfColor::White, "loot");
    ++sc_loot_;
  }
  for (const Vec3i& p : ruins.power_nodes) {
    add_prop(p.x, p.y, p.z, '!', DfColor::Yellow, "power node");
    ++sc_power_;
  }
  for (const Vec3i& p : ruins.spawn_points) {
    add_prop(p.x, p.y, p.z, 'X', DfColor::Magenta, "ai spawn");
  }

  // Угрозы в подземелье: по два маркера каждого вида на полу разных комнат.
  const DfColor hazard_color[3] = {DfColor::Red, DfColor::Green, DfColor::LightGreen};
  const char hazard_glyph[3] = {'F', '~', 'R'}; // fire, gas, radiation
  const char* hazard_label[3] = {"fire", "gas", "radiation"};
  for (int kind = 0; kind < 3; ++kind) {
    const std::size_t room_index = static_cast<std::size_t>(kind);
    if (room_index >= ruins.rooms.size()) {
      break;
    }
    const Vec3i center = ruins.rooms[room_index].center;
    add_prop(center.x, center.y, center.z, hazard_glyph[kind], hazard_color[kind],
             hazard_label[kind]);
    add_prop(center.x + 1, center.y, center.z, hazard_glyph[kind], hazard_color[kind],
             hazard_label[kind]);
  }
}

void NeonDepths::place_resource_markers(const std::vector<Vec3i>& ore_tiles,
                                        const std::vector<Vec3i>& water_tiles) {
  const auto place = [&](const std::vector<Vec3i>& tiles, int max_count, char glyph, DfColor fg,
                         const char* label, int& counter) {
    if (tiles.empty() || max_count <= 0) {
      return;
    }
    const int count = std::min<int>(max_count, static_cast<int>(tiles.size()));
    // Каждый тайл из collect_*_tiles уже лежит на своём z, поэтому бур/насос
    // на разных слоях получается даже при простом шаге по списку.
    const int stride = std::max(1, static_cast<int>(tiles.size()) / count);
    for (int i = 0; i < count; ++i) {
      const std::size_t index = std::min<std::size_t>(
          static_cast<std::size_t>(i) * static_cast<std::size_t>(stride), tiles.size() - 1);
      const Vec3i& p = tiles[index];
      add_prop(p.x, p.y, p.z, glyph, fg, label);
      ++counter;
    }
  };

  place(ore_tiles, 6, 'D', DfColor::Yellow, "drill", sc_ore_);
  place(water_tiles, 4, 'W', DfColor::LightBlue, "pump", sc_water_);
}

void NeonDepths::tick(std::int64_t count) {
  if (!demo_started_ || count <= 0) {
    return;
  }
  const auto ticks = static_cast<int>(std::min<std::int64_t>(count, kMaxTicksPerCall));
  for (int i = 0; i < ticks; ++i) {
    advance_clock();
  }
}

// M47-MAIN-BALANCE: пересобирает вёдра склада еды и сбрасывает транзиентный
// остаток порчи (после load накопление идёт заново, расхождение <= 1 порции).
// sc_food_stock_ всегда равен сумме ведер.
void NeonDepths::reset_food_storage(std::int64_t stored, std::int64_t fresh) {
  food_storage_.clear();
  const std::int64_t stored_units = std::clamp<std::int64_t>(stored, 0, kFoodCap);
  food_storage_.add(FoodBucket::Stored, stored_units);
  const std::int64_t room = kFoodCap - food_storage_.total();
  const std::int64_t fresh_units = std::clamp<std::int64_t>(fresh, 0, room);
  food_storage_.add(FoodBucket::Fresh, fresh_units);
  sc_food_stock_ = food_storage_.total();
}

std::int64_t NeonDepths::add_food(FoodBucket bucket, std::int64_t units) {
  if (units <= 0) {
    return 0;
  }
  const std::int64_t accepted = food_storage_.add(bucket, units);
  if (accepted < units) {
    sc_food_wasted_ += units - accepted;
  }
  sc_food_stock_ = food_storage_.total();
  return accepted;
}

std::int64_t NeonDepths::take_food(std::int64_t units) {
  if (units <= 0) {
    return 0;
  }
  const std::int64_t taken = food_storage_.take(units);
  sc_food_stock_ = food_storage_.total();
  return taken;
}

// Скот для труда/покрытия: только Livestock (козы/курицы), собаки не входят.
std::int64_t NeonDepths::livestock_count() const {
  std::int64_t count = 0;
  for (const Animal& animal : tamed_animals_.animals()) {
    if (animal.role == AnimalRole::Livestock &&
        (animal.kind == AnimalKind::Goat || animal.kind == AnimalKind::Chicken)) {
      ++count;
    }
  }
  return count;
}

// M40-LABOR-01 / M47-MAIN-BALANCE: дневная раскладка труда. Считается раз в
// игровые сутки до tick_farms()/tick_tamed_animals(), чтобы обе подсистемы
// видели свежие доли. Фермеры получают приоритет: farmers = min(needed, pool),
// на скот идёт остаток пула. farmers_needed = ceil(farms/6), herders_needed =
// ceil(livestock/8) (собаки не входят); при нуле грядок/скота — 0.
// Покрытие стада (D-013) выставляет AnimalSystem::coverage(herders): только
// покрытый скот пасётся, размножается и даёт продукцию. animal_factor убран.
void NeonDepths::update_labor() {
  const std::int64_t farms = static_cast<std::int64_t>(farms_.size());
  const std::int64_t livestock = livestock_count();
  const std::int64_t farmers_needed =
      farms > 0 ? (farms + kPlotsPerFarmer - 1) / kPlotsPerFarmer : 0;
  const std::int64_t herders_needed =
      livestock > 0 ? (livestock + kAnimalsPerHerder - 1) / kAnimalsPerHerder : 0;
  std::int64_t pool = living_count() * kLaborSharePercent / 100;
  if (pool < 1) {
    pool = 1; // голодная/пустая колония всё равно тянет минимальный труд
  }
  const std::int64_t farmers = std::min(farmers_needed, pool);
  const std::int64_t herders = std::min(herders_needed, std::max<std::int64_t>(0, pool - farmers));
  sc_farmers_ = farmers;
  sc_herders_ = herders;
  sc_farmers_needed_ = farmers_needed;
  sc_herders_needed_ = herders_needed;
  sc_farm_factor_ = farmers_needed > 0
                        ? std::clamp(static_cast<double>(farmers) / farmers_needed, 0.0, 1.0)
                        : 1.0;
  const std::int64_t needed_total = farmers_needed + herders_needed;
  sc_labor_factor_ =
      needed_total > 0
          ? std::clamp(static_cast<double>(farmers + herders) / static_cast<double>(needed_total),
                       0.0, 1.0)
          : 1.0;
  sc_herd_covered_ = static_cast<std::int64_t>(
      tamed_animals_.coverage(static_cast<std::uint32_t>(std::max<std::int64_t>(0, herders)),
                              static_cast<std::uint32_t>(kAnimalsPerHerder)));
}

// M31-INT-01: одни игровые сутки на грядках. Созревшая культура собирается в
// начале суток (она созрела за прошедший день) и сразу пересаживается — так
// урожай не «зависает» на грядке, а зрелое состояние видно в статусе не меньше
// дня. Погибшая (засуха/мороз) простаивает до следующего дня и пересаживается
// на следующем шаге. Остальные грядки получают ровно один дневной шаг роста.
// Возвращает собранные порции еды; журнал пишется только при событии.
std::int64_t NeonDepths::tick_farms() {
  if (crops_.empty()) {
    return 0;
  }
  // tick == 0 — признак «не посеяно» (contracts sim/food/crop.hpp), поэтому
  // посев на нулевом тике сдвигаем на 1.
  const auto plant_tick = static_cast<std::uint32_t>(clock_.tick != 0u ? clock_.tick : 1u);

  // Условия дня общие для всей витрины: вода — влажность почвы погоды, почва
  // фиксирована 1.0, температура — комнатная (грядки считаются укрытыми от
  // заморозков; мороз и снег всё равно замедляют рост через множитель погоды).
  CropClimate climate;
  climate.water = weather_system_.soil_moisture();
  climate.soil = 1.0f;
  climate.temp_dk = static_cast<float>(kRoomTemperatureDk);
  // Грядки укрыты: зимний минимум множителя не опускается ниже 0.5, иначе
  // в январе культура не успевает созреть за разумные 10–14 дней.
  // M40-LABOR-01: нехватка фермеров замедляет рост (farm_factor), но сбор с
  // уже созревшей культуры не масштабируется — урожай снимается полностью.
  climate.weather_growth_mult = std::max(0.5f, weather_system_.crop_growth_multiplier()) *
                                static_cast<float>(sc_farm_factor_);

  // M47-MAIN-BALANCE (D-012): витрина по умолчанию растит Grain — профиль
  // crop_profile(Grain): growth 0.35/сут, harvest 3, ведро stored (180 сут).
  // Выбор культуры игроком — вне рамок M47.
  const CropParams grain_params = nd::crop_params(CropKind::Grain);

  std::int64_t harvested = 0;
  std::int64_t died = 0;
  for (auto& entry : crops_) {
    CropState& state = entry.second;
    if (state.mature) {
      harvested += static_cast<std::int64_t>(harvest_crop(state, grain_params));
      (void)plant_crop(state, plant_tick);
      continue;
    }
    if (!state.planted() || state.dead) {
      (void)plant_crop(state, plant_tick);
      continue;
    }
    const CropTickResult result = tick_crop(state, climate, 1.0f, grain_params);
    if (result.died) {
      ++died;
    }
  }

  // event_log_ держит 5 строк: пишем одну сводку за сутки и только если было
  // событие (иначе журнал затёр бы историю колонии).
  if (harvested > 0 || died > 0) {
    std::string note = "[neon-depths] farm: harvest=";
    note += std::to_string(harvested);
    note += " died=" + std::to_string(died);
    event_log_.push_back(std::move(note));
    if (event_log_.size() > 5) {
      event_log_.erase(event_log_.begin());
    }
  }
  return harvested;
}

// M37-FIX-01: живые жители. residents_/resident_vitals_ растут и режутся
// вместе, но после дикого load/старых данных размеры могут разойтись, поэтому
// обход ограничен min(): за границу resident_vitals_ не читаем. Мёртвый житель
// остаётся в residents_ (индексы воркеров/сейва не сдвигаются), но населением,
// целью и входом миграционного гейта больше не считается.
std::int64_t NeonDepths::living_count() const {
  const std::size_t count = std::min(residents_.size(), resident_vitals_.size());
  std::int64_t living = 0;
  for (std::size_t i = 0; i < count; ++i) {
    if (!resident_vitals_[i].dead) {
      ++living;
    }
  }
  return living;
}

// M37-FIX-01: дневная вода витрины. sc_water_ — число водных тайлов, на
// которые place_resource_markers поставила насосы 'W' (до четырёх), и это же
// число восстанавливается из sidecar. Насос даёт kWaterPerPumpPerDay порций в
// сутки поверх базового подвоза; при нуле насосов поведение прежнее (30).
std::int64_t NeonDepths::water_gain_per_day() const {
  return kWaterPerDayBase + kWaterPerPumpPerDay * static_cast<std::int64_t>(sc_water_);
}

// M37-FIX-01: линия удара рейдера. Классический целочисленный Bresenham по
// тайлам в плоскости from.z (рейдер и жители витрины стоят на поверхности):
// концы не проверяются, промежуточные тайлы — да. Стена (kTileTypeWall)
// блокирует удар; пол, пустота, дверь, лестница и вода — нет. Тайл вне мира
// считается препятствием: стрелять «за край» нельзя.
bool NeonDepths::raid_line_blocked(Vec3i from, Vec3i to) const {
  int x = static_cast<int>(from.x);
  int y = static_cast<int>(from.y);
  const int x1 = static_cast<int>(to.x);
  const int y1 = static_cast<int>(to.y);
  const int dx = x1 >= x ? x1 - x : x - x1;
  const int dy = y1 >= y ? y1 - y : y - y1;
  const int sx = x < x1 ? 1 : -1;
  const int sy = y < y1 ? 1 : -1;
  int err = dx - dy;
  // Верхняя граница шагов — манхэттенское расстояние: защита от зацикливания,
  // если координаты когда-нибудь перестанут быть целыми тайлами.
  for (int guard = 0; guard <= dx + dy; ++guard) {
    if (x == x1 && y == y1) {
      return false; // дошли до жителя, стены на линии нет
    }
    const int e2 = 2 * err;
    if (e2 > -dy) {
      err -= dy;
      x += sx;
    }
    if (e2 < dx) {
      err += dx;
      y += sy;
    }
    if (x == x1 && y == y1) {
      return false; // житель на своём тайле — его не проверяем
    }
    const Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), from.z};
    if (!world_.in_bounds(pos)) {
      return true;
    }
    if (world_.at(pos).type == kTileTypeWall) {
      return true;
    }
  }
  return false;
}

void NeonDepths::advance_clock() {
  ++clock_.tick;
  ++clock_.tick_in_day;
  if (clock_.tick_in_day >= kTicksPerDay) {
    clock_.tick_in_day = 0;
    ++clock_.day;
    if (clock_.day > kDaysPerMonth) {
      clock_.day = 1;
      ++clock_.month;
      if (clock_.month > kMonthsPerYear) {
        clock_.month = 1;
        ++clock_.year;
      }
    }
    // Караваны двигаются ровно раз в игровые сутки (1200 тиков), а не чаще:
    // advance_day стоит только в ветке смены дня.
    trade_system_.advance_day(clock_.tick);
    ++trade_days_;
    // M47-MAIN-BALANCE (D-012/D-019): порча ведер идёт в начале игровых суток
    // до нового прихода (FoodStorage/spoil_day, дробный остаток как D-019).
    const std::uint32_t spoiled_today = food_storage_.spoil_day(1.0f);
    sc_food_spoiled_ += static_cast<std::int64_t>(spoiled_today);
    sc_food_stock_ = food_storage_.total();
    // M40-LABOR-01: сначала раскладываем труд на сутки, и только потом грядки
    // и скот используют свежие доли (farm_factor/coverage стада).
    update_labor();
    // M31-INT-01: грядки дают еду только через сбор созревшей культуры; рост
    // идёт от влажности почвы и множителя погоды (tick_farms). Урожай Grain
    // идёт в ведро stored; база 12 — в fresh (M47-MAIN-BALANCE).
    const std::int64_t farm_harvest_raw = tick_farms();
    const std::int64_t farm_harvest = add_food(FoodBucket::Stored, farm_harvest_raw);
    sc_food_produced_ += farm_harvest;
    harvest_ema_.sample(static_cast<double>(farm_harvest), kHarvestEmaAlpha);
    last_day_farm_harvest_ = farm_harvest;
    const std::int64_t base_food = add_food(FoodBucket::Fresh, kFoodPerDayBase);
    sc_food_produced_ += base_food;
    // M37-FIX-01 / M47-MAIN-BALANCE: вода = база + насосы; переполнение
    // потолка копится в sc_water_wasted и не входит в sc_water_produced.
    const std::int64_t water_gain = water_gain_per_day();
    const std::int64_t water_room = std::max<std::int64_t>(0, kWaterCap - sc_water_stock_);
    const std::int64_t water_accepted = std::min(water_gain, water_room);
    if (water_gain > water_accepted) {
      sc_water_wasted_ += water_gain - water_accepted;
    }
    sc_water_stock_ += water_accepted;
    sc_water_produced_ += water_accepted;
    // M13-INT-01: раз в игровые сутки генератор может выдать петицию колонии.
    poll_colony_event();
    // M47-LOOP-01: цели и обучение проверяются раз в 20 тиков (в конце
    // advance_clock), а не только по смене суток.
    // M32-INT-03: домашние животные кормятся и приручаются, культура даёт
    // дневной бонус настроения/общения и иногда проводит праздник.
    tick_tamed_animals();
    tick_culture();
    // M36-INT-01: суточное старение отношений до form_pairs(). decay(1, 0) тянет
    // мнение к 0 на 1/день (55 -> 25 за 30 дней, поэтому пары складываются в
    // первые дни); память остывает только в tick_decay (1/день и забывание
    // слабых записей старше 7 суток) — дефолтные 25/день стирали Fight-память
    // за 4 дня, и 7-суточный порог забывания не срабатывал.
    relations_.decay(1, 0);
    tick_decay(relations_, clock_.tick, 7u * kTicksPerDay);
    // M32-INT-02: бытовые конфликты, затем трибунал судит новые дела;
    // приговоры применяются сразу (тюрьма/порка/изгнание/штраф) и пишутся в журнал.
    step_disputes();
    (void)justice_.tribunal();
    process_justice_verdicts();
    // M37-INT-01: разговоры живых взрослых строят взаимное мнение, чтобы после
    // смертей и миграций появлялись новые пары. Стоит до form_pairs(), иначе
    // брак в этом дне не успел бы сложиться.
    step_social_life();
    // M22-INT-01: раз в день — пары по взаимному мнению, затем беременность/
    // роды/взросление. События пишем в журнал (виден в UI/статусе).
    {
      std::vector<FamilyEvent> family_events;
      family_.form_pairs(relations_, worker_ids_, clock_.tick, &family_events);
      const FamilyChildSpawner spawner{&NeonDepths::family_child_spawn, this};
      (void)family_.tick_day(family_rng_, spawner, clock_.tick, &family_events);
      for (const FamilyEvent& event : family_events) {
        const char* text = "семья";
        if (event.kind == FamilyEventKind::PairFormed) {
          text = "семья: образована пара";
        } else if (event.kind == FamilyEventKind::Pregnancy) {
          text = "семья: беременность";
        } else if (event.kind == FamilyEventKind::Birth) {
          text = "семья: родился ребёнок";
        } else if (event.kind == FamilyEventKind::Adulthood) {
          text = "семья: ребёнок вырос";
        }
        event_log_.push_back(std::string("[neon-depths] ") + text);
        if (event_log_.size() > 5) {
          event_log_.erase(event_log_.begin());
        }
      }
    }
    // M38-TRADE-01: караваны привозят еду/камень, ограбления отнимают запас.
    // Разбор идёт в конце суток, а не сразу за advance_day: журнал держит всего
    // пять строк, и суд/семья этого же дня вытеснили бы «караван: …» ещё до
    // того, как строка попадёт в статус/UI. Начисления от порядка внутри дня не
    // зависят, а событие всё равно обрабатывается ровно один раз (курсор).
    process_trade_events();
  }
  // M13-INT-01: погода детерминирована от seed и тика (ленивый догон отрезков).
  weather_system_.tick(clock_.tick);
  const float dt = 1.0f / static_cast<float>(kTickHz);
  // M47-MAIN-FIRE: ветер из WeatherState каждый тик; шаг огня 1 Гц копит dt,
  // события (ожоги/счётчики/журнал) забираем каждый базовый тик.
  {
    const WeatherState& weather = weather_system_.state();
    fire_.set_wind(weather.wind_x, weather.wind_y);
  }
  fire_.update(world_, dt);
  maybe_fire_lightning();
  process_fire_events();
  if (power_system_) {
    power_system_->tick(dt);
  }
  if (mining_system_) {
    mining_system_->tick(dt);
  }
  if (belts_) {
    // M11-INT-03: сначала выход буровых попадает на вход ленты, затем лента
    // сдвигается — предмет начинает движение в том же тике.
    if (clock_.tick % kIndustryFeedTicks == 0u) {
      feed_belt_from_mining();
    }
    belts_->tick(dt);
    // M11-INT-04: приёмник забирает то, что доехало до конца ленты.
    sink_belt_output();
  }
  smelt_step();
  // M11-INT-06: волна мигрантов раз в kMigrantWaveTicks тиков (и colony-лог).
  step_migration();
  // M11-INT-07: строка про запасы еды/воды раз в 200 тиков (10 с).
  if (clock_.tick % kFoodLogTicks == 0u && clock_.tick != 0u) {
    std::string food = "[neon-depths] food: food=";
    food += std::to_string(sc_food_stock_);
    food += " water=" + std::to_string(sc_water_stock_);
    food += " fed=" + std::to_string(sc_fed_);
    food += " watered=" + std::to_string(sc_watered_);
    food += " produced=" + std::to_string(sc_food_produced_);
    food += " eaten=" + std::to_string(sc_food_eaten_);
    godot::UtilityFunctions::print(to_godot_string(food));
  }
  if (clock_.tick % kProductionLogTicks == 0u && clock_.tick != 0u) {
    std::string production = "[neon-depths] production: ore=";
    production += std::to_string(sc_stock_ore_);
    production += " bars=" + std::to_string(sc_stock_bars_);
    production += " smelted=" + std::to_string(sc_bars_smelted_);
    production += " waste=" + std::to_string(sc_smelt_waste_);
    godot::UtilityFunctions::print(to_godot_string(production));
  }
  if (work_) {
    work_->tick();
    // M18-WORK-01: завершённые dig/chop пополняют склад камнем/деревом.
    // M47-LOOP-01: счётчики завершённых заданий и построенных клеток (v14).
    work::WorkCompletion completion;
    while (work_->take_completion(completion)) {
      // M47-LOOP-01 (ревью): завершение стартовой копки витрины (setup_work)
      // не является работой игрока и не двигает sc_completed_jobs/цель work.
      const bool showcase_job = showcase_job_ids_.erase(completion.job) != 0;
      if (!showcase_job) {
        ++sc_completed_jobs_;
      }
      if (completion.kind == work::DesignationKind::Dig) {
        stockpile_add(kStoneDefId, 1);
      } else if (completion.kind == work::DesignationKind::Chop) {
        stockpile_add(kWoodDefId, 1);
      } else if (completion.kind == work::DesignationKind::Build) {
        ++sc_built_tiles_;
      }
    }
    for (std::size_t i = 0; i < worker_ids_.size() && i < residents_.size(); ++i) {
      if (worker_ids_[i] == kNoEntity) {
        continue;
      }
      // Мёртвого жителя работа больше не двигает.
      if (i < resident_vitals_.size() && resident_vitals_[i].dead) {
        continue;
      }
      // Истощённый житель не работает (M11-INT-06): позиция от WorkSystem не
      // применяется, он стоит на месте.
      if (i < resident_effects_.size() && resident_effects_[i].exhausted) {
        continue;
      }
      // M19-INT-01: обедающий тоже не двигается.
      if (i < meal_until_.size() && meal_until_[i] > clock_.tick) {
        continue;
      }
      // M32-INT-02: заключённый и изгнанный не работают (эффективно простаивают).
      if (i < prison_until_.size() && prison_until_[i] > clock_.tick) {
        continue;
      }
      if (i < exiled_.size() && exiled_[i]) {
        continue;
      }
      if (const work::WorkerState* state = work_->worker(worker_ids_[i]); state != nullptr) {
        residents_[i].pos = state->pos;
      }
    }
    if (clock_.tick % 200u == 0u) {
      godot::UtilityFunctions::print(
          "[neon-depths] work jobs=", static_cast<std::int64_t>(work_->job_count()),
          " done=", static_cast<std::int64_t>(work_->completed_count()));
    }
  }
  if (clock_.tick % 20u == 0u) {
    for (Resident& resident : residents_) {
      needs_system_.tick(resident.needs, 0.4f); // 1 с = 0.4 игрового часа
    }
  }
  if (clock_.tick % 40u == 0u) {
    for (Resident& resident : residents_) {
      mood_system_.tick(resident.mood, resident.thoughts, resident.needs, resident.personality,
                        clock_.tick, 0.8f / 24.0f); // 2 с = 0.8 игрового часа
    }
  }
  step_residents();
  step_raiders();
  // M11-INT-05: звери шагают/кусают до медицинского прохода, чтобы укус в этом
  // же тике был обработан медиком, а смерть посчитана update_deaths().
  step_animals();
  // M32-INT-03: собаки-охранники проверяют хищников (раз в 100 тиков).
  step_tamed_guards();
  // Рейд бьёт до медицинского прохода: рана успевает быть обработана в том же
  // тике, а смерти фиксируются после обоих проходов.
  step_raid_damage();
  step_health();
  update_deaths();
  // M42-INT-01: содержание культуры — после кормления жителей в этом тике.
  if (culture_upkeep_due_) {
    culture_upkeep_due_ = false;
    pay_culture_upkeep();
  }
  // M47-LOOP-01: цели 10+4 и обучение 7 шагов — не реже раза в 20 тиков
  // (1 с при 20 Гц). Проверка после всех подсистем тика, чтобы прогресс
  // (работа, население, рейд) был виден в том же тике.
  if (clock_.tick % kGoalEvalIntervalTicks == 0u) {
    evaluate_milestones();
  }
}

void NeonDepths::step_raiders() {
  if (!raid_active_ || world_.size.x <= 0 || world_.size.y <= 0) {
    return;
  }
  const int cx = static_cast<int>(world_.size.x) / 2;
  const int cy = static_cast<int>(world_.size.y) / 2;
  // M39-RAID-01: цель — ближайший живой житель в радиусе агра, иначе центр
  // колонии. Центр фиксирован, поэтому вдалеке цель не «дрожит» вслед за
  // работой жителей и рейдер не разворачивается на каждом тике.
  constexpr int kRaidAggroTiles = 12;
  // M37-FIX-01: рейдер не входит в стену. Дверь в витрине тоже блокирует шаг:
  // у kTileTypeDoor нет открытого/закрытого состояния, а step_residents()
  // пускает жителей только на пол/пустоту, поэтому «проходимой» дверь была бы
  // односторонней — рейдер прошёл бы сквозь запертую для хозяев дверь.
  // Вне мира — блок (рейдер не уходит за край сетки).
  const auto blocked = [this](Vec3i candidate) {
    if (!world_.in_bounds(candidate)) {
      return true;
    }
    const std::uint8_t type = world_.at(candidate).type;
    return type == kTileTypeWall || type == kTileTypeDoor;
  };
  const auto abs_int = [](int value) { return value < 0 ? -value : value; };
  for (std::size_t i = 0; i < raiders_.size(); ++i) {
    if ((clock_.tick + i) % 8u != 0u) {
      continue;
    }
    Vec3i& pos = raiders_[i].pos;
    Vec3i target{static_cast<std::int16_t>(cx), static_cast<std::int16_t>(cy), pos.z};
    int best_resident_distance = kRaidAggroTiles + 1;
    for (std::size_t j = 0; j < residents_.size(); ++j) {
      if (j < resident_vitals_.size() && resident_vitals_[j].dead) {
        continue;
      }
      const int distance = chebyshev_distance(pos, residents_[j].pos);
      if (distance < best_resident_distance) {
        best_resident_distance = distance;
        target = residents_[j].pos;
        target.z = pos.z; // высота рейдера не меняется
      }
    }
    const int current = chebyshev_distance(pos, target);
    const int dx = static_cast<int>(target.x) - static_cast<int>(pos.x);
    const int dy = static_cast<int>(target.y) - static_cast<int>(pos.y);
    const int dir_x = dx > 0 ? 1 : (dx < 0 ? -1 : 0);
    const int dir_y = dy > 0 ? 1 : (dy < 0 ? -1 : 0);
    const bool x_dominant = abs_int(dx) >= abs_int(dy);

    // Четыре соседних тайла в детерминированном порядке: сначала оси к цели,
    // затем противоположные. Стена/дверь/край мира отбрасываются.
    Vec3i candidates[4];
    int candidate_count = 0;
    const auto add_candidate = [&](int step_x, int step_y) {
      if (step_x == 0 && step_y == 0) {
        return;
      }
      const Vec3i candidate{static_cast<std::int16_t>(pos.x + step_x),
                            static_cast<std::int16_t>(pos.y + step_y), pos.z};
      if (blocked(candidate)) {
        return;
      }
      for (int k = 0; k < candidate_count; ++k) {
        if (candidates[k].x == candidate.x && candidates[k].y == candidate.y) {
          return;
        }
      }
      candidates[candidate_count++] = candidate;
    };
    add_candidate(dir_x, 0);
    add_candidate(0, dir_y);
    add_candidate(-dir_x, 0);
    add_candidate(0, -dir_y);

    // Сначала ищем строгое уменьшение дистанции; если его нет — разрешаем
    // равнодистанционный обход. Шаг, увеличивающий дистанцию, запрещён.
    int best_distance = current + 1;
    for (int k = 0; k < candidate_count; ++k) {
      const int distance = chebyshev_distance(candidates[k], target);
      if (distance <= current && distance < best_distance) {
        best_distance = distance;
      }
    }
    if (best_distance > current) {
      continue; // все ходы ухудшают позицию — рейдер стоит
    }

    // Tie-break (детерминированный): доминирующая ось к цели, затем большее
    // отклонение по младшей оси (продолжение обхода, а не возврат), затем
    // меньшие y и x. Рост отклонения по младшей оси и есть защита от
    // осцилляции: рейдер обходит препятствие в одну сторону, пока главная ось
    // не освободится, и лишь потом выравнивается.
    Vec3i best = pos;
    bool have_best = false;
    bool best_dominant_toward = false;
    int best_minor_delta = 0;
    for (int k = 0; k < candidate_count; ++k) {
      const Vec3i& candidate = candidates[k];
      if (chebyshev_distance(candidate, target) != best_distance) {
        continue;
      }
      const int step_x = static_cast<int>(candidate.x) - static_cast<int>(pos.x);
      const int step_y = static_cast<int>(candidate.y) - static_cast<int>(pos.y);
      const bool dominant_toward =
          x_dominant ? (dir_x != 0 && step_x == dir_x) : (dir_y != 0 && step_y == dir_y);
      const int minor_delta =
          x_dominant ? abs_int(static_cast<int>(candidate.y) - static_cast<int>(target.y))
                     : abs_int(static_cast<int>(candidate.x) - static_cast<int>(target.x));
      bool better = false;
      if (!have_best) {
        better = true;
      } else if (dominant_toward != best_dominant_toward) {
        better = dominant_toward;
      } else if (minor_delta != best_minor_delta) {
        better = minor_delta > best_minor_delta;
      } else if (candidate.y != best.y) {
        better = candidate.y < best.y;
      } else if (candidate.x != best.x) {
        better = candidate.x < best.x;
      }
      if (better) {
        best = candidate;
        have_best = true;
        best_dominant_toward = dominant_toward;
        best_minor_delta = minor_delta;
      }
    }
    if (have_best) {
      pos = best;
    }
  }
}

// --- M11-INT-05: дикая фауна -----------------------------------------------

// Девять зверей вокруг центра поверхности: 4 оленя, 2 кабана, 3 волка.
// Позиция выводится из seed (animal_noise) и проверяется по проходимости;
// если шумовые попытки не нашли тайл, работает детерминированный обход колец.
void NeonDepths::place_animals() {
  animals_.clear();
  sc_animal_attacks_ = 0;
  if (world_.size.x <= 0 || world_.size.y <= 0 || world_.size.z <= 0) {
    return;
  }
  const int cx = static_cast<int>(world_.size.x) / 2;
  const int cy = static_cast<int>(world_.size.y) / 2;
  const int surface = static_cast<int>(site_surface_z(params_));

  const auto spawn = [&](std::uint8_t species, int min_radius, int max_radius) {
    Vec3i tile{};
    bool found = false;
    const std::uint64_t base = static_cast<std::uint64_t>(animals_.size()) * 131u;
    for (int attempt = 0; attempt < 256 && !found; ++attempt) {
      const std::uint64_t noise = animal_noise(seed_, base + static_cast<std::uint64_t>(attempt));
      const int radius =
          min_radius +
          static_cast<int>(noise % static_cast<std::uint64_t>(max_radius - min_radius + 1));
      // 8 направлений без <cmath>: четвёрка осей и четвёрка диагоналей.
      const int dir_x[8] = {1, 1, 0, -1, -1, -1, 0, 1};
      const int dir_y[8] = {0, 1, 1, 1, 0, -1, -1, -1};
      const int dir = static_cast<int>((noise >> 32u) % 8u);
      const int jitter_x = static_cast<int>((noise >> 16u) % 5u) - 2;
      const int jitter_y = static_cast<int>((noise >> 20u) % 5u) - 2;
      const Vec3i candidate{
          static_cast<std::int16_t>(std::clamp(cx + dir_x[dir] * radius + jitter_x, 0,
                                               static_cast<int>(world_.size.x) - 1)),
          static_cast<std::int16_t>(std::clamp(cy + dir_y[dir] * radius + jitter_y, 0,
                                               static_cast<int>(world_.size.y) - 1)),
          static_cast<std::int16_t>(surface)};
      if (animal_tile_walkable(world_, candidate)) {
        tile = candidate;
        found = true;
      }
    }
    if (!found) {
      // Запасной путь: кольца вокруг центра, детерминированно.
      for (int ring = 1; ring <= 40 && !found; ++ring) {
        for (int dy = -ring; dy <= ring && !found; ++dy) {
          for (int dx = -ring; dx <= ring && !found; ++dx) {
            if (dx * dx + dy * dy > ring * ring) {
              continue;
            }
            const Vec3i candidate{static_cast<std::int16_t>(
                                      std::clamp(cx + dx, 0, static_cast<int>(world_.size.x) - 1)),
                                  static_cast<std::int16_t>(
                                      std::clamp(cy + dy, 0, static_cast<int>(world_.size.y) - 1)),
                                  static_cast<std::int16_t>(surface)};
            if (animal_tile_walkable(world_, candidate)) {
              tile = candidate;
              found = true;
            }
          }
        }
      }
    }
    if (!found) {
      tile = Vec3i{static_cast<std::int16_t>(cx), static_cast<std::int16_t>(cy),
                   static_cast<std::int16_t>(surface)};
    }
    WildAnimal animal;
    animal.pos = tile;
    animal.species = species;
    animal.alive = true;
    animal.cooldown = 0;
    animals_.push_back(animal);
  };

  for (std::size_t i = 0; i < kDeerCount; ++i) {
    spawn(kSpeciesDeer, 8, 20);
  }
  for (std::size_t i = 0; i < kBoarCount; ++i) {
    spawn(kSpeciesBoar, 6, 16);
  }
  for (std::size_t i = 0; i < kWolfCount; ++i) {
    // Волки стартуют в пределах видимости (kWolfSightTiles = 12 от жителей,
    // которые держатся центра), иначе они бы просто блуждали и не охотились.
    spawn(kSpeciesWolf, 7, 11);
  }
}

// Укус волка: тот же путь, что у рейда, — DamageEvent через body::HealthSystem.
// Успех считается только при applied, кулдаун взводится на 100 тиков.
void NeonDepths::animal_bite(WildAnimal& animal, std::size_t resident) {
  if (animal.cooldown > clock_.tick || resident >= resident_vitals_.size()) {
    return;
  }
  ResidentVitals& vitals = resident_vitals_[resident];
  if (vitals.dead) {
    return;
  }
  const BodyPartId bite_parts[4] = {3, 4, 7, 8};
  DamageEvent event;
  event.target = kNoEntity;
  event.part = bite_parts[(clock_.tick / kAnimalBiteCooldownTicks + resident) % 4u];
  event.type = WoundType::Bite;
  event.energy_j = kAnimalBiteEnergyJ;
  event.penetration = kAnimalBitePenetration;
  event.from = animal.pos;
  event.tissue_layer = kNoTissueLayer; // слой выводит сама health-система
  const body::DamageOutcome outcome =
      health_system_.apply_damage(vitals.body, vitals.health, event, clock_.tick);
  if (outcome.applied) {
    ++sc_animal_attacks_;
    animal.cooldown = clock_.tick + kAnimalBiteCooldownTicks;
    // M32-INT-02: укус — нападение. Нападавший — зверь (свой диапазон id),
    // жертва — житель, урон оцениваем по энергии укуса (25 Дж ≈ 0.125).
    const std::size_t animal_index = static_cast<std::size_t>(&animal - animals_.data());
    const EntityId attacker =
        static_cast<EntityId>(0x40000000u + static_cast<std::uint32_t>(animal_index));
    // M34-INT-01: запоминаем, кто укусил и когда: смерть в пределах
    // kMurderWindowTicks заводит дело Murder, а не только Assault.
    if (resident < last_attacker_.size() && resident < last_attack_tick_.size()) {
      last_attacker_[resident] = attacker;
      last_attack_tick_[resident] = clock_.tick;
    }
    const float damage = std::min(1.0f, kAnimalBiteEnergyJ / 200.0f);
    report_assault(attacker, resident, damage, kJusticeAssaultCooldownTicks);
  }
}

// Шаг фауны раз в kAnimalStepTicks тиков (со сдвигом по индексу, чтобы звери не
// шагали синхронно). Волк идёт к ближайшему живому жителю и кусает на
// дистанции <= 1; олень/кабан убегают от ближайшей угрозы (волк или житель) в
// радиусе kPreyFleeTiles, иначе блуждают. В стены/воду звери не заходят.
void NeonDepths::step_animals() {
  if (animals_.empty()) {
    return;
  }
  const auto nearest_resident = [&](Vec3i from, int max_distance) {
    std::size_t best = resident_vitals_.size();
    int best_distance = max_distance + 1;
    for (std::size_t j = 0; j < residents_.size() && j < resident_vitals_.size(); ++j) {
      if (resident_vitals_[j].dead) {
        continue;
      }
      const int distance = chebyshev_distance(from, residents_[j].pos);
      if (distance < best_distance) {
        best_distance = distance;
        best = j;
      }
    }
    return best;
  };
  const auto nearest_wolf = [&](Vec3i from, int max_distance) {
    std::size_t best = animals_.size();
    int best_distance = max_distance + 1;
    for (std::size_t j = 0; j < animals_.size(); ++j) {
      if (!animals_[j].alive || animals_[j].species != kSpeciesWolf) {
        continue;
      }
      const int distance = chebyshev_distance(from, animals_[j].pos);
      if (distance < best_distance) {
        best_distance = distance;
        best = j;
      }
    }
    return best;
  };

  for (std::size_t i = 0; i < animals_.size(); ++i) {
    WildAnimal& animal = animals_[i];
    if (!animal.alive || (clock_.tick + static_cast<Tick>(i)) % kAnimalStepTicks != 0u) {
      continue;
    }
    Vec3i next = animal.pos;
    bool moved = false;

    if (animal.species == kSpeciesWolf) {
      const std::size_t target = nearest_resident(animal.pos, kWolfSightTiles);
      if (target != resident_vitals_.size()) {
        const Vec3i target_pos = residents_[target].pos;
        const int distance = chebyshev_distance(animal.pos, target_pos);
        if (distance <= 1) {
          animal_bite(animal, target); // стоим и кусаем, не толкаемся
          continue;
        }
        const int dx = static_cast<int>(target_pos.x) - static_cast<int>(animal.pos.x);
        const int dy = static_cast<int>(target_pos.y) - static_cast<int>(animal.pos.y);
        if (dx > 0) {
          next.x = static_cast<std::int16_t>(next.x + 1);
        } else if (dx < 0) {
          next.x = static_cast<std::int16_t>(next.x - 1);
        }
        if (dy > 0) {
          next.y = static_cast<std::int16_t>(next.y + 1);
        } else if (dy < 0) {
          next.y = static_cast<std::int16_t>(next.y - 1);
        }
        moved = true;
      } else {
        // Жителей рядом нет — волк блуждает как добыча.
        const std::uint64_t noise = animal_noise(clock_.tick / kAnimalStepTicks + 17u, i);
        const int directions[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        const int dir = static_cast<int>(noise % 4u);
        next.x = static_cast<std::int16_t>(next.x + directions[dir][0]);
        next.y = static_cast<std::int16_t>(next.y + directions[dir][1]);
        moved = true;
      }
    } else {
      // Добыча: ближайшая угроза — волк или житель в радиусе kPreyFleeTiles.
      const std::size_t wolf = nearest_wolf(animal.pos, kPreyFleeTiles);
      const std::size_t human = nearest_resident(animal.pos, kPreyFleeTiles);
      Vec3i threat{};
      bool has_threat = false;
      if (wolf != animals_.size()) {
        threat = animals_[wolf].pos;
        has_threat = true;
      }
      if (human != resident_vitals_.size()) {
        const Vec3i human_pos = residents_[human].pos;
        if (!has_threat ||
            chebyshev_distance(animal.pos, human_pos) < chebyshev_distance(animal.pos, threat)) {
          threat = human_pos;
          has_threat = true;
        }
      }
      if (has_threat) {
        // Убегаем: шаг по каждой оси от угрозы.
        if (threat.x > animal.pos.x && next.x > 0) {
          --next.x;
        } else if (threat.x < animal.pos.x && next.x + 1 < world_.size.x) {
          ++next.x;
        }
        if (threat.y > animal.pos.y && next.y > 0) {
          --next.y;
        } else if (threat.y < animal.pos.y && next.y + 1 < world_.size.y) {
          ++next.y;
        }
        moved = true;
      } else {
        const std::uint64_t noise = animal_noise(clock_.tick / kAnimalStepTicks, i);
        const int directions[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        const int dir = static_cast<int>(noise % 4u);
        next.x = static_cast<std::int16_t>(next.x + directions[dir][0]);
        next.y = static_cast<std::int16_t>(next.y + directions[dir][1]);
        moved = true;
      }
    }

    if (!moved || (next.x == animal.pos.x && next.y == animal.pos.y)) {
      continue;
    }
    // Диагональ может быть занята (стена/вода): пробуем по одной оси, иначе
    // зверь остаётся на месте. Это же спасает волка от «залипания» у стены.
    const Vec3i candidates[3] = {next, Vec3i{next.x, animal.pos.y, animal.pos.z},
                                 Vec3i{animal.pos.x, next.y, animal.pos.z}};
    for (const Vec3i& candidate : candidates) {
      if (candidate.x == animal.pos.x && candidate.y == animal.pos.y) {
        continue;
      }
      if (animal_tile_walkable(world_, candidate)) {
        animal.pos = candidate;
        break;
      }
    }
  }
}

// --- M32-INT-03: домашние животные и культура ------------------------------

// Свободный проходимый тайл поверхности рядом с `near`: кольца до max_radius,
// без жителей, диких и домашних животных. Нужен и животным, и местам
// культуры, поэтому вынесен в общий helper. Культуру он не смотрит: порядок
// «животные -> культура» и так ставит места после зверей.
Vec3i NeonDepths::find_showcase_spot(Vec3i near, int max_radius) const {
  const int surface = static_cast<int>(site_surface_z(params_));
  const int world_x = static_cast<int>(world_.size.x);
  const int world_y = static_cast<int>(world_.size.y);
  if (world_x <= 0 || world_y <= 0 || surface < 0 || surface >= world_.size.z) {
    return near;
  }
  const auto occupied = [this](Vec3i pos) {
    for (const Resident& resident : residents_) {
      if (resident.pos.x == pos.x && resident.pos.y == pos.y) {
        return true;
      }
    }
    for (const WildAnimal& animal : animals_) {
      if (animal.alive && animal.pos.x == pos.x && animal.pos.y == pos.y) {
        return true;
      }
    }
    for (const Animal& animal : tamed_animals_.animals()) {
      if (animal.pos.x == pos.x && animal.pos.y == pos.y) {
        return true;
      }
    }
    return false;
  };
  const int base_x = static_cast<int>(near.x);
  const int base_y = static_cast<int>(near.y);
  for (int radius = 0; radius <= max_radius; ++radius) {
    for (int dy = -radius; dy <= radius; ++dy) {
      for (int dx = -radius; dx <= radius; ++dx) {
        if ((dx < 0 ? -dx : dx) != radius && (dy < 0 ? -dy : dy) != radius) {
          continue; // только внешнее кольцо: ближние уже проверены
        }
        const Vec3i candidate{static_cast<std::int16_t>(std::clamp(base_x + dx, 0, world_x - 1)),
                              static_cast<std::int16_t>(std::clamp(base_y + dy, 0, world_y - 1)),
                              static_cast<std::int16_t>(surface)};
        if (!animal_tile_walkable(world_, candidate) || occupied(candidate)) {
          continue;
        }
        return candidate;
      }
    }
  }
  return Vec3i{static_cast<std::int16_t>(std::clamp(base_x, 0, world_x - 1)),
               static_cast<std::int16_t>(std::clamp(base_y, 0, world_y - 1)),
               static_cast<std::int16_t>(surface)};
}

// Шесть домашних зверей рядом с центром колонии (resident[0]): 2 козы и
// 2 курицы — скот, 2 собаки — охрана (guarding = true). tame = false,
// tameness01 = 0.1: приручение даёт только кормление в дневной ветке.
// id — отдельный диапазон 0x70000000, чтобы не путать с волками/рейдерами в
// делах правосудия. M33-SAVE-06: состояние входит в sidecar v10; для v1–v9
// функция пересоздаёт зверей заново после load.
void NeonDepths::setup_tamed_animals() {
  tamed_animals_.clear();
  // Домашние звери едят раз в день: 0.25 голода/сутки и порция корма 1.0
  // (feed снижает hunger01 на 0.5) держат их сытыми; порог приручения 0.6 —
  // неделя кормления, а не бесконечность.
  // M42-INT-01 + M44-ANIMALS-06: хотим, чтобы выпас не обнулял голод (иначе
  // скот никогда не ест со склада, не приручается и не разводится: с дефолтной
  // ставкой 0.6 на пастбище 0.8 голод каждый день падал в 0, tamed=2 — только
  // собаки). Но set_params санитизирует graze_hunger_per_day >= hunger_per_day
  // (M44: полное пастбище не слабее дневного голода), поэтому запрошенные 0.1
  // поднимаются до 0.25. Итог на пастбище 0.8: снимается 0.25 * 0.8 = 0.2 из
  // 0.25, остаётся +0.05/сутки — скот голоден примерно раз в 10 дней и
  // получает порцию со склада, приручение и разведение работают (проба 60000:
  // tamed=14, молоко/яйца 221/221).
  AnimalParams params;
  params.hunger_per_day = 0.25f;
  params.graze_hunger_per_day = 0.1f;
  params.tame_threshold = 0.6f;
  tamed_animals_.set_params(params);
  sc_animals_ = 0;
  sc_tamed_ = 0;
  if (world_.size.x <= 0 || world_.size.y <= 0 || world_.size.z <= 0 || residents_.empty()) {
    return;
  }
  const Vec3i anchor = residents_[0].pos;
  const AnimalKind kinds[6] = {AnimalKind::Goat,    AnimalKind::Goat, AnimalKind::Chicken,
                               AnimalKind::Chicken, AnimalKind::Dog,  AnimalKind::Dog};
  const int offsets[6][2] = {{-3, -1}, {-4, 1}, {-1, -3}, {1, -3}, {3, -2}, {4, 0}};
  for (int i = 0; i < 6; ++i) {
    const int target_x = std::clamp(static_cast<int>(anchor.x) + offsets[i][0], 0,
                                    static_cast<int>(world_.size.x) - 1);
    const int target_y = std::clamp(static_cast<int>(anchor.y) + offsets[i][1], 0,
                                    static_cast<int>(world_.size.y) - 1);
    Animal animal;
    animal.id = static_cast<EntityId>(kTamedAnimalIdBase + static_cast<std::uint32_t>(i));
    animal.kind = kinds[i];
    animal.role = kinds[i] == AnimalKind::Dog ? AnimalRole::Guard : AnimalRole::Livestock;
    animal.health01 = 1.0f;
    animal.hunger01 = 0.0f;
    animal.tameness01 = kTamedStartTameness01;
    animal.tame = false;
    animal.guarding = animal.role == AnimalRole::Guard;
    animal.pos = find_showcase_spot(
        Vec3i{static_cast<std::int16_t>(target_x), static_cast<std::int16_t>(target_y), anchor.z},
        kShowcaseSpotRadius);
    (void)tamed_animals_.add(animal);
  }
  sc_animals_ = static_cast<std::int64_t>(tamed_animals_.size());
  update_labor();
}

// Игровые сутки домашних животных: продукция, голод, кормление из общего
// запаса еды и пересчёт sc_tamed_. Вызов ровно один раз за сутки, поэтому одно
// животное получает не больше одной порции в день. Сытые (hunger01 <= 0.5) не
// едят. M34-INT-01: молоко коз и яйца кур из AnimalDayResult попадают в склад
// (fresh; излишек сверх kFoodCap — в sc_food_wasted_) и в sc_milk_/sc_eggs_.
// M47-MAIN-BALANCE (D-013): animal_factor убран; продукция 1:1 к корму,
// 1 молоко/яйцо = 1 еда; кормит только покрытый скот (coverage() в update_labor),
// недокормленные (health01 <= 0) удаляются самим AnimalSystem::tick_day.
void NeonDepths::tick_tamed_animals() {
  last_day_animal_food_ = 0;
  if (tamed_animals_.empty()) {
    animal_food_ema_.sample(0.0, kHarvestEmaAlpha);
    sc_herd_feed_per_day_ = static_cast<std::int64_t>(tamed_animals_.herd_feed_units_per_day());
    return;
  }
  // M34-INT-01: продукция за прошедший день. Молоко коз и яйца кур — еда:
  // hunger01 < 0.8 и health01 > 0.3 проверяет сам AnimalSystem, голодные и
  // больные звери дают 0. Сумма идёт в общий склад (ведро fresh) и в
  // сессионные счётчики, а не в отдельный «молочный» запас.
  // M42-INT-01/M44-ANIMALS-06: выпас назначается ДО tick_day — это дневная
  // ставка, которую AnimalSystem применяет один раз за сутки. Животное вне
  // пастбища получает 0 и ест со склада, иначе оно навсегда сохранило бы
  // последний pasture01 и перестало голодать. Непокрытый скот (D-013) graze не
  // получает и пастбище отзывается.
  // D-013/D-024: выпас отвязан от тайла (tile_is_pasture больше не гейт);
  // graze_all назначает пастбище только покрытому скоту (coverage() в
  // update_labor) и отзывает его у непокрытых/не-скота.
  sc_grazed_ += static_cast<std::int64_t>(tamed_animals_.graze_all(kAnimalGrazePasture01));
  const AnimalDayResult products = tamed_animals_.tick_day(1.0f);
  const std::int64_t milk = static_cast<std::int64_t>(products.milk);
  const std::int64_t eggs = static_cast<std::int64_t>(products.eggs);
  const std::int64_t produced = milk + eggs;
  std::int64_t animal_accepted = 0;
  if (produced > 0) {
    animal_accepted = add_food(FoodBucket::Fresh, produced);
    sc_food_produced_ += animal_accepted;
    last_day_animal_food_ = animal_accepted;
    sc_milk_ += milk;
    sc_eggs_ += eggs;
    std::string note = "[neon-depths] animals: milk=+";
    note += std::to_string(milk);
    note += " eggs=+" + std::to_string(eggs);
    note += " food=" + std::to_string(sc_food_stock_);
    push_log_line(std::move(note));
  }
  // M47-MAIN-BALANCE: EMA зачисленной продукции скота (после потолка) —
  // вход гейта миграции (D-012).
  animal_food_ema_.sample(static_cast<double>(animal_accepted), kHarvestEmaAlpha);
  for (const Animal& animal : tamed_animals_.animals()) {
    if (sc_food_stock_ <= 0) {
      break;
    }
    if (!(animal.hunger01 > kAnimalFeedHunger01)) {
      continue;
    }
    // feed не меняет размер вектора, поэтому обход по ссылке безопасен.
    if (tamed_animals_.feed(animal.id, kAnimalFeedAmount)) {
      if (take_food(1) == 1) {
        // M33-BAL-01: порция скота — тоже съеденная еда (баланс склада честный).
        ++sc_food_eaten_;
        ++sc_herd_feed_;
      }
    }
  }
  // M34-INT-02: после голода и кормления пары уже сыты, поэтому разведение
  // идёт следом за кормлением, а не перед ним.
  tick_animal_breeding();
  sc_animals_ = static_cast<std::int64_t>(tamed_animals_.size());
  sc_herd_feed_per_day_ = static_cast<std::int64_t>(tamed_animals_.herd_feed_units_per_day());
  std::int64_t tamed = 0;
  for (const Animal& animal : tamed_animals_.animals()) {
    if (animal.tame) {
      ++tamed;
    }
  }
  sc_tamed_ = tamed;
}

// M34-INT-02: разведение домашних животных. Вызывается из дневной ветки,
// поэтому clock_.tick кратен kTicksPerDay; проверка (день % 3 == 0) даёт одну
// попытку на каждые kAnimalBreedDayInterval суток. За попытку каждый вид
// (Goat, Chicken) получает не больше одного потомка: Dog — охрана двора и не
// разводится, Wolf — не домашний. Пара обязана быть приручённой, сытой
// (hunger01 < 0.5) и здоровой (health01 > 0.5); кулдаун breed_cooldown_days и
// потолок AnimalParams::max_animals проверяет AnimalSystem::breed, поэтому
// лимит стада живёт в модуле animals, а не здесь.
void NeonDepths::tick_animal_breeding() {
  const AnimalParams& params = tamed_animals_.params();
  if (tamed_animals_.empty() || tamed_animals_.size() >= params.max_animals) {
    return;
  }
  if (((clock_.tick / kTicksPerDay) % kAnimalBreedDayInterval) != 0u) {
    return;
  }
  const AnimalKind bred_kinds[2] = {AnimalKind::Goat, AnimalKind::Chicken};
  for (const AnimalKind kind : bred_kinds) {
    EntityId parent_a = kNoEntity;
    EntityId parent_b = kNoEntity;
    for (const Animal& animal : tamed_animals_.animals()) {
      if (animal.kind != kind || !animal.tame || animal.breed_cooldown_days > 0.0f) {
        continue;
      }
      if (!(animal.hunger01 < kAnimalBreedHunger01) || !(animal.health01 > kAnimalBreedHealth01)) {
        continue;
      }
      if (parent_a == kNoEntity) {
        parent_a = animal.id;
        continue;
      }
      parent_b = animal.id;
      break; // ссылки на animals() дальше не держим: breed() мутирует вектор
    }
    if (parent_a == kNoEntity || parent_b == kNoEntity) {
      continue;
    }
    // id потомка: 0x71000000 + sc_animal_births_. После load счётчик поднят по
    // старшему сохранённому id (apply_saved_fauna_culture), а проход по занятым
    // id остаётся страховкой для обрезанного файла: до лимита стада.
    std::uint32_t offset = static_cast<std::uint32_t>(sc_animal_births_);
    EntityId child_id = static_cast<EntityId>(kAnimalChildIdBase + offset);
    while (tamed_animals_.find(child_id) != nullptr) {
      ++offset;
      if (offset >= params.max_animals) {
        child_id = kNoEntity;
        break;
      }
      child_id = static_cast<EntityId>(kAnimalChildIdBase + offset);
    }
    if (child_id == kNoEntity || !tamed_animals_.breed(parent_a, parent_b, child_id)) {
      continue;
    }
    sc_animal_births_ = static_cast<std::int64_t>(offset) + 1;
    std::string note = "[neon-depths] animals: приплод ";
    note += kind == AnimalKind::Goat ? "коза" : "курица";
    note += " herd=" + std::to_string(tamed_animals_.size());
    note += " births=" + std::to_string(sc_animal_births_);
    push_log_line(std::move(note));
    if (tamed_animals_.size() >= params.max_animals) {
      return; // стадо упёрлось в потолок: второй вид в этот день уже не плодим
    }
  }
}

// Охрана двора: раз в kGuardAlertTicks тиков приручённая собака с флагом
// guarding ищет ближайшего волка (дикая фауна) или рейдера в guard_radius.
// Найденный хищник — строка в event_log; жители в 6 тайлах получают +10 к
// безопасности. Собака не приручена (tame = false) — guard_alert её
// игнорирует, поэтому до первого кормления лай не срабатывает.
void NeonDepths::step_tamed_guards() {
  if (tamed_animals_.empty() || (clock_.tick % kGuardAlertTicks) != 0u) {
    return;
  }
  // Хищники витрины в терминах AnimalSystem: живые волки (id 0x40000000,
  // как в делах правосудия) и рейдеры (0x50000000). Тип Animal здесь —
  // домашняя запись AnimalSystem, дикая WildAnimal только донор позиции.
  std::vector<Animal> predators;
  predators.reserve(animals_.size() + raiders_.size());
  for (std::size_t i = 0; i < animals_.size(); ++i) {
    const WildAnimal& wild = animals_[i];
    if (!wild.alive || wild.species != kSpeciesWolf) {
      continue;
    }
    Animal predator;
    predator.id = static_cast<EntityId>(0x40000000u + static_cast<std::uint32_t>(i));
    predator.kind = AnimalKind::Wolf;
    predator.role = AnimalRole::Wild;
    predator.pos = wild.pos;
    predators.push_back(predator);
  }
  for (std::size_t i = 0; i < raiders_.size(); ++i) {
    Animal predator;
    predator.id = static_cast<EntityId>(0x50000000u + static_cast<std::uint32_t>(i));
    predator.kind = AnimalKind::Wolf; // для guard_alert важен только хищник
    predator.role = AnimalRole::Wild;
    predator.pos = raiders_[i].pos;
    predators.push_back(predator);
  }
  if (predators.empty()) {
    return;
  }
  for (const Animal& dog : tamed_animals_.animals()) {
    if (dog.kind != AnimalKind::Dog || !dog.tame || !dog.guarding) {
      continue;
    }
    const EntityId threat = tamed_animals_.guard_alert(dog.id, predators);
    if (threat == kNoEntity) {
      continue;
    }
    // Рейдеры живут в своём диапазоне id: журнал различает волка и рейдера,
    // а «собака облаяла волка» остаётся ровно для волка (acceptance M32-INT-03).
    const bool raider_threat = static_cast<std::uint32_t>(threat) >= 0x50000000u;
    push_log_line(raider_threat ? "[neon-depths] собака облаяла рейдера"
                                : "[neon-depths] собака облаяла волка");
    for (std::size_t i = 0; i < residents_.size(); ++i) {
      if (i < resident_vitals_.size() && resident_vitals_[i].dead) {
        continue;
      }
      if (chebyshev_distance(dog.pos, residents_[i].pos) > kGuardComfortTiles) {
        continue;
      }
      satisfy_need(residents_[i].needs, NeedKind::Safety, kGuardSafetyPoints);
    }
    break; // одна строка и одна волна спокойствия за проверку
  }
}

// Три места культуры у центра: храм, таверна и искусство на проходимых
// тайлах. quality01 — 0.8..0.9 по задаче; бонус дня считается CultureSystem.
// M33-SAVE-06: места входят в sidecar v10; для v1–v9 создаются заново.
void NeonDepths::setup_culture() {
  culture_.clear();
  culture_rng_ = Rng{seed_ ^ 0xC0FFEE1234ull};
  next_culture_tick_ = 0;
  sc_culture_bonus_ = 0.0;
  sc_festivals_ = 0;
  if (world_.size.x <= 0 || world_.size.y <= 0 || world_.size.z <= 0 || residents_.empty()) {
    return;
  }
  const Vec3i anchor = residents_[0].pos;
  struct VenueSpec {
    VenueKind kind;
    float quality01;
    int dx;
    int dy;
    // M42-INT-01: дневное содержание места (единицы еды-эквивалента). Раньше
    // add_venue() получал upkeep по умолчанию 0, и tick_culture нечего было
    // списывать; теперь места требуют содержания, как в v10-блоке sidecar.
    float upkeep;
  };
  const VenueSpec specs[3] = {{VenueKind::Shrine, kShrineQuality01, -7, 4, kShrineUpkeepPerDay},
                              {VenueKind::Tavern, kTavernQuality01, 7, 4, kTavernUpkeepPerDay},
                              {VenueKind::Art, kArtQuality01, 9, 0, kArtUpkeepPerDay}};
  for (const VenueSpec& spec : specs) {
    const int target_x =
        std::clamp(static_cast<int>(anchor.x) + spec.dx, 0, static_cast<int>(world_.size.x) - 1);
    const int target_y =
        std::clamp(static_cast<int>(anchor.y) + spec.dy, 0, static_cast<int>(world_.size.y) - 1);
    const Vec3i pos = find_showcase_spot(
        Vec3i{static_cast<std::int16_t>(target_x), static_cast<std::int16_t>(target_y), anchor.z},
        kShowcaseSpotRadius);
    (void)culture_.add_venue(spec.kind, spec.quality01, pos, spec.upkeep);
  }
}

// M33-SAVE-06: применить блоки v10 поверх свежесозданных setup_tamed_animals()/
// setup_culture(). clear() у AnimalSystem сохраняет AnimalParams (их выставил
// setup_tamed_animals), поэтому звери восстанавливаются с теми же id/видом/
// ролью/долями/позицией; tame/guarding возвращаются из флагов файла (add()
// мог поднять tame по достигнутому tameness01). Места культуры создаются
// add_venue в порядке файла: id выдаются 0..n-1, поэтому active=false
// применяется к id, который вернул add_venue. sc_animals_/sc_tamed_ и
// sc_culture_bonus_ — производные кеши: пересчитываются от восстановленного
// состояния, в файл не пишутся.
void NeonDepths::apply_saved_fauna_culture() {
  tamed_animals_.clear();
  for (const SavedAnimal& saved : loaded_animals_) {
    Animal animal;
    animal.id = static_cast<EntityId>(saved.id);
    animal.kind = static_cast<AnimalKind>(saved.kind);
    animal.role = static_cast<AnimalRole>(saved.role);
    animal.health01 = saved.health01;
    animal.hunger01 = saved.hunger01;
    animal.tameness01 = saved.tameness01;
    animal.tame = (saved.flags & 1u) != 0u;
    animal.guarding = (saved.flags & 2u) != 0u;
    animal.pos = saved.pos;
    if (!tamed_animals_.add(animal)) {
      continue; // load_demo_state отсекает дубли id, сюда мусор не доходит
    }
    // add() поднимает tame, если tameness01 достиг порога: сохранённый флаг —
    // источник истины, поэтому возвращаем ровно то, что было в файле.
    if (Animal* restored = tamed_animals_.find(animal.id)) {
      restored->tame = animal.tame;
      restored->guarding = animal.guarding;
    }
  }
  sc_animals_ = static_cast<std::int64_t>(tamed_animals_.size());
  std::int64_t tamed = 0;
  for (const Animal& animal : tamed_animals_.animals()) {
    if (animal.tame) {
      ++tamed;
    }
  }
  sc_tamed_ = tamed;
  // M34-INT-02: счётчик родов поднимается по старшему сохранённому id приплода
  // (0x71000000 + n), чтобы новые дети после load не получили занятый номер и
  // нумерация осталась плотной. Для v1–v9 приплода нет — остаётся нулём.
  std::uint32_t child_count = 0;
  for (const Animal& animal : tamed_animals_.animals()) {
    const std::uint32_t raw = animal_raw_id(animal.id);
    if (raw >= kAnimalChildIdBase) {
      child_count = std::max(child_count, raw - kAnimalChildIdBase + 1u);
    }
  }
  sc_animal_births_ = static_cast<std::int64_t>(child_count);

  culture_.clear();
  std::vector<VenueId> venue_ids;
  venue_ids.reserve(loaded_venues_.size());
  for (const SavedVenue& saved : loaded_venues_) {
    venue_ids.push_back(culture_.add_venue(static_cast<VenueKind>(saved.kind), saved.quality01,
                                           saved.pos, saved.upkeep));
  }
  for (std::size_t i = 0; i < loaded_venues_.size(); ++i) {
    if (loaded_venues_[i].active == 0u && venue_ids[i] != kNoVenue) {
      (void)culture_.set_active(venue_ids[i], false);
    }
  }
  // Дневной бонус — чистая функция мест и населения; кеш восстанавливается,
  // чтобы get_status сразу после load показывал то же число, что до save
  // (сами дельты уже применены к жителям и лежат в sidecar).
  const CultureBonus bonus = culture_.daily_bonus(static_cast<std::uint32_t>(residents_.size()));
  sc_culture_bonus_ = static_cast<double>(bonus.mood_delta);
}

// M34-SAVE-07: восстановление дел и сроков тюрьмы из v11. Индексы участников
// уже проверены load_demo_state; здесь только маппинг на worker_ids_ и
// синтетические id для внешних нападавших (волк/рейдер), которых после load
// среди жителей нет. Дела восстанавливаются ровно с сохранёнными приговорами,
// повторный трибунал их не пересматривает (last_judged_ = case_count).
// M37-FIX-02: victim_index == -1 тоже получает синтетический id
// (kExternalVictimIdBase + номер): с kNoEntity is_valid_crime отвергал дело
// (жертва обязательна), и restore_case молча терял его. Возврат restore_case
// проверяется: отказ (kNoCase) считается в sc_justice_restore_failures_, но не
// обрывает цикл — остальные дела восстанавливаются. Sidecar при этом не
// отвергается: битые записи уже отсеяны load_demo_state, а kNoCase здесь может
// означать только конфликт дедупликации/пустой worker id.
void NeonDepths::apply_saved_justice() {
  justice_.clear();
  sc_justice_restore_failures_ = 0;
  for (std::size_t case_index = 0; case_index < loaded_cases_.size(); ++case_index) {
    const SavedJusticeCase& saved = loaded_cases_[case_index];
    CrimeRecord crime;
    crime.type = static_cast<CrimeType>(saved.type);
    crime.damage = saved.damage;
    crime.tick = saved.tick;
    if (saved.accused_index >= 0 &&
        static_cast<std::size_t>(saved.accused_index) < worker_ids_.size()) {
      crime.accused = worker_ids_[static_cast<std::size_t>(saved.accused_index)];
    } else {
      crime.accused =
          static_cast<EntityId>(kExternalAccusedIdBase + static_cast<std::uint32_t>(case_index));
    }
    if (saved.victim_index >= 0 &&
        static_cast<std::size_t>(saved.victim_index) < worker_ids_.size()) {
      crime.victim = worker_ids_[static_cast<std::size_t>(saved.victim_index)];
    } else {
      crime.victim =
          static_cast<EntityId>(kExternalVictimIdBase + static_cast<std::uint32_t>(case_index));
    }
    crime.witnesses.reserve(saved.witnesses.size());
    for (const std::int32_t index : saved.witnesses) {
      if (index >= 0 && static_cast<std::size_t>(index) < worker_ids_.size()) {
        crime.witnesses.push_back(worker_ids_[static_cast<std::size_t>(index)]);
      }
    }
    crime.evidence = saved.evidence;
    if (justice_.restore_case(crime, static_cast<Verdict>(saved.verdict)) ==
        JusticeSystem::kNoCase) {
      ++sc_justice_restore_failures_;
    }
  }
  last_judged_ = static_cast<std::uint32_t>(justice_.case_count());
  sc_verdicts_ = static_cast<std::int64_t>(justice_.case_count());
  prison_until_ = loaded_prison_until_;
  prison_until_.resize(residents_.size(), 0);
  exiled_.assign(residents_.size(), false);
}

// Игровые сутки культуры: daily_bonus (настроение + общение) всем живым и
// редкий праздник. next_culture_tick_ страхует от повторного применения
// бонуса в один день (ветка и так вызывается на смене суток, но после load
// часы могут прийти с середины дня). social_delta идёт через satisfy_need,
// mood_delta — прямо в Mood::mood с клампом -100..100.
void NeonDepths::tick_culture() {
  if (culture_.empty() || residents_.empty()) {
    return;
  }
  if (clock_.tick < next_culture_tick_) {
    return;
  }
  next_culture_tick_ = clock_.tick + kTicksPerDay;
  const auto pop = static_cast<std::uint32_t>(residents_.size());
  const CultureBonus bonus = culture_.daily_bonus(pop);
  sc_culture_bonus_ = static_cast<double>(bonus.mood_delta);
  const int mood_delta = static_cast<int>(bonus.mood_delta + 0.5f);
  for (std::size_t i = 0; i < residents_.size(); ++i) {
    if (i < resident_vitals_.size() && resident_vitals_[i].dead) {
      continue;
    }
    residents_[i].mood.mood = static_cast<std::int16_t>(
        std::clamp<int>(static_cast<int>(residents_[i].mood.mood) + mood_delta, -100, 100));
    if (bonus.social_delta > 0.0f) {
      satisfy_need(residents_[i].needs, NeedKind::Social, bonus.social_delta);
    }
  }
  // M42-INT-01: ежедневное содержание активных мест оплачивается в конце этого
  // же тика после кормления жителей (step_health) — см. pay_culture_upkeep().
  // Здесь только поднимаем флаг, чтобы порядок «сначала паёк, потом культура»
  // не зависел от места вызова в ветке смены суток.
  culture_upkeep_due_ = true;
  const auto day = static_cast<std::uint32_t>(clock_.tick / kTicksPerDay);
  if (culture_.maybe_festival(day, pop, culture_rng_)) {
    ++sc_festivals_;
    push_log_line("[neon-depths] праздник: культура собрала колонию");
  }
}

// M42-INT-01: сумма содержания активных мест в целых единицах. daily_upkeep —
// O(1)-кеш CultureSystem; клампятся NaN/отрицательные и +inf/огромные значения
// до каста в int64 (ревью: иначе +inf/1e38 из сейва — UB).
std::int64_t NeonDepths::culture_upkeep_units() const {
  return clamp_upkeep_units(static_cast<double>(daily_upkeep(culture_)));
}

// M42-INT-01 / M47-MAIN-BALANCE (D-013) / M47-MAIN-UPKEEP (D-020):
// фактическая оплата содержания культуры. Вызывается из advance_clock после
// step_health(), чтобы жители успели поесть в этот тик; еда берётся только из
// излишка над резервом (2 * living_count() — тот же резерв, что у гейта
// миграции), камень не тратится.
//   * Неоплаченный остаток (включая долг прошлых суток) не теряется молча:
//     он переносится в sc_culture_upkeep_debt_ и гасится со следующим
//     содержанием; в журнал пишется «долг N перенесён».
//   * При нехватке закрывается одно место в порядке худшей отдачи таверна →
//     храм → искусство (D-013).
//   * Закрытие обратимо: открывается одно место — последнее закрытое или
//     самое дешёвое (tie-break: последнее закрытое, затем искусство → храм →
//     таверна), и только если излишка после оплаты активных мест хватает на
//     его стоимость с запасом (1 + cushion) = 2× (стоимость резервируется,
//     без дребезга на границе излишка).
void NeonDepths::pay_culture_upkeep() {
  if (culture_.empty()) {
    return;
  }
  const std::int64_t upkeep_units = culture_upkeep_units();
  const std::int64_t carried_debt = std::max<std::int64_t>(0, sc_culture_upkeep_debt_);
  const std::int64_t max_total = static_cast<std::int64_t>(kMaxTotalUpkeepUnits);
  const std::int64_t due = std::min<std::int64_t>(upkeep_units + carried_debt, max_total);
  std::int64_t remaining = due;
  const std::int64_t reserve = living_count() * kMigrantFoodReservePerResident;
  const std::int64_t food_surplus = std::max<std::int64_t>(0, sc_food_stock_ - reserve);
  const std::int64_t from_food = std::min(food_surplus, remaining);
  std::int64_t paid = 0;
  if (from_food > 0) {
    paid = take_food(from_food);
    remaining -= paid;
  }
  sc_culture_upkeep_ += static_cast<double>(paid);
  if (remaining > 0) {
    // D-020: остаток (неоплаченная часть содержания + прошлый долг) переносится
    // на следующие сутки, а не сгорает. Потолок — защита int64 от мод-сейва.
    sc_culture_upkeep_debt_ = std::min<std::int64_t>(remaining, max_total);
    // D-013: порядок закрытия таверна → храм → искусство (худшая отдача
    // «настроение/еда» первой). Закрываем не больше одного места в сутки.
    const VenueKind close_order[3] = {VenueKind::Tavern, VenueKind::Shrine, VenueKind::Art};
    VenueId doomed = kNoVenue;
    VenueKind doomed_kind = VenueKind::Shrine;
    for (const VenueKind kind : close_order) {
      for (const Venue& venue : culture_.venues()) {
        if (venue.active && venue.kind == kind) {
          doomed = venue.id;
          doomed_kind = kind;
          break;
        }
      }
      if (doomed != kNoVenue) {
        break;
      }
    }
    if (doomed != kNoVenue && culture_.set_active(doomed, false)) {
      last_closed_venue_ = doomed;
      ++sc_culture_closed_;
      std::string note = "[neon-depths] культура: содержание не оплачено (-";
      note += std::to_string(remaining);
      note += "), место закрыто (";
      note += doomed_kind == VenueKind::Tavern
                  ? "таверна"
                  : (doomed_kind == VenueKind::Shrine ? "храм" : "искусство");
      note += "), долг ";
      note += std::to_string(sc_culture_upkeep_debt_);
      note += " перенесён";
      push_log_line(std::move(note));
    }
    return;
  }
  sc_culture_upkeep_debt_ = 0;
  // Содержание активных мест (и долг) оплачено. Одно закрытое место
  // возвращаем в строй: выбираем самое дешёвое, при равенстве — последнее
  // закрытое, затем порядок лучшей отдачи искусство → храм → таверна.
  const VenueKind reopen_order[3] = {VenueKind::Art, VenueKind::Shrine, VenueKind::Tavern};
  auto reopen_rank = [&reopen_order](VenueKind kind) -> int {
    for (int i = 0; i < 3; ++i) {
      if (reopen_order[i] == kind) {
        return i;
      }
    }
    return 3;
  };
  const Venue* reopen_venue = nullptr;
  for (const Venue& venue : culture_.venues()) {
    if (venue.active) {
      continue;
    }
    if (reopen_venue == nullptr) {
      reopen_venue = &venue;
      continue;
    }
    const bool cheaper = venue.upkeep < reopen_venue->upkeep;
    const bool same_cost = venue.upkeep == reopen_venue->upkeep;
    const bool prefer_last_closed =
        venue.id == last_closed_venue_ && reopen_venue->id != last_closed_venue_;
    const bool prefer_order = reopen_venue->id != last_closed_venue_ &&
                              reopen_rank(venue.kind) < reopen_rank(reopen_venue->kind);
    if (cheaper || (same_cost && (prefer_last_closed || prefer_order))) {
      reopen_venue = &venue;
    }
  }
  if (reopen_venue == nullptr) {
    return;
  }
  const VenueId reopen = reopen_venue->id;
  const VenueKind reopen_kind = reopen_venue->kind;
  const std::int64_t reopen_cost = clamp_upkeep_units(static_cast<double>(reopen_venue->upkeep));
  // D-020: стоимость возврата резервируется с cushion: излишек после оплаты
  // активных мест должен покрыть (1 + cushion) × reopen_cost = 2×, иначе
  // место закроется на следующие сутки — дребезг на границе излишка.
  const std::int64_t reopen_required =
      std::min<std::int64_t>(reopen_cost * (1 + kCultureReopenCushionDays), max_total);
  const std::int64_t surplus_after = std::max<std::int64_t>(0, sc_food_stock_ - reserve);
  if (surplus_after >= reopen_required && culture_.set_active(reopen, true)) {
    if (last_closed_venue_ == reopen) {
      last_closed_venue_ = kNoVenue;
    }
    ++sc_culture_opened_;
    std::string note = "[neon-depths] культура: содержание оплачено, место открыто (";
    note += reopen_kind == VenueKind::Tavern
                ? "таверна"
                : (reopen_kind == VenueKind::Shrine ? "храм" : "искусство");
    note += ")";
    push_log_line(std::move(note));
  }
}

// --- M11-INT-06: рост колонии ---------------------------------------------

// Свободен ли тайл для нового жителя: проходимость (пол/пустота, без воды) и
// отсутствие живого зверя на клетке.
bool NeonDepths::spawn_tile_free(Vec3i pos) const {
  if (!animal_tile_walkable(world_, pos)) {
    return false;
  }
  for (const WildAnimal& animal : animals_) {
    if (animal.alive && animal.pos.x == pos.x && animal.pos.y == pos.y && animal.pos.z == pos.z) {
      return false;
    }
  }
  return true;
}

// Волна мигрантов раз в kMigrantWaveTicks тиков. Житель приходит с полными
// нуждами, своим Body/Health и записью в WorkSystem; worker_ids_ растёт вместе
// с residents_, поэтому индексы воркеров не сдвигаются. Позиция — детерминированно
// от seed/тика на свободном тайле вокруг центра, не поверх волков и стен.
void NeonDepths::step_migration() {
  if (!demo_started_ || clock_.tick == 0 || clock_.tick % kMigrantWaveTicks != 0u) {
    return;
  }
  if (residents_.size() < kPopulationCap) {
    const std::uint64_t wave_noise = animal_noise(seed_, clock_.tick / kMigrantWaveTicks + 9000u);
    std::size_t wave = kMigrantWaveMin + static_cast<std::size_t>(
                                             wave_noise % (kMigrantWaveMax - kMigrantWaveMin + 1u));
    wave = std::min(wave, kPopulationCap - residents_.size());
    // M47-MAIN-BALANCE (D-012): гейт миграции. future_pop = living + wave;
    //   * резервы: food >= food_reserve_units(future_pop, 2), вода >= 1·future_pop;
    //   * EMA зачисленного урожая/скота прогрета (>= migration_ema_warmup_days);
    //   * производство = 12 + floor(harvest_ema) + floor(animal_food_ema) и
    //     вода = база + насосы покрывают расход выросшей колонии, включая корм
    //     стада, содержание активных мест культуры и ceil(порчи ведер).
    // Причина отказа пишется в лог/статус не чаще раза в сутки (волна сама
    // раз в сутки): gate: reserve|warmup|food|water.
    const std::int64_t living = living_count();
    const std::int64_t future_pop = living + static_cast<std::int64_t>(wave);
    const std::int64_t herd_feed_units =
        static_cast<std::int64_t>(tamed_animals_.herd_feed_units_per_day());
    const double spoil_per_day = food_storage_.spoil_per_day();
    const std::int64_t food_need =
        food_need_units(future_pop, herd_feed_units, culture_upkeep_units(), spoil_per_day,
                        static_cast<double>(kFoodPerResidentPerDay));
    const std::int64_t water_need =
        water_need_units(future_pop, static_cast<double>(kWaterPerResidentPerDay));
    const std::int64_t reserve_food =
        food_reserve_units(future_pop, kMigrantFoodReservePerResident);
    const std::int64_t reserve_water =
        water_reserve_units(future_pop, kMigrantWaterReservePerResident);
    const std::int64_t harvest_floor =
        static_cast<std::int64_t>(std::floor(std::max(0.0, harvest_ema_.value)));
    const std::int64_t animal_floor =
        static_cast<std::int64_t>(std::floor(std::max(0.0, animal_food_ema_.value)));
    const std::int64_t food_per_day = kFoodPerDayBase + harvest_floor + animal_floor;
    const std::int64_t water_per_day = water_gain_per_day();
    const char* reject_reason = nullptr;
    if (food_storage_.total() < reserve_food || sc_water_stock_ < reserve_water) {
      reject_reason = "reserve";
    } else if (harvest_ema_.samples <= kMigrationEmaWarmupDays ||
               animal_food_ema_.samples <= kMigrationEmaWarmupDays) {
      // step_migration идёт после дневного sample(): на 3-й волне samples==3,
      // это ещё конец 3-х суток прогрева — гейт открывается с 4-х суток.
      reject_reason = "warmup";
    } else if (food_per_day < food_need) {
      reject_reason = "food";
    } else if (water_per_day < water_need) {
      reject_reason = "water";
    }
    if (reject_reason == nullptr) {
      sc_migration_gate_reason_.clear();
      for (std::size_t m = 0; m < wave; ++m) {
        if (!spawn_resident()) {
          break; // ставить некуда — волна заканчивается раньше
        }
      }
    } else {
      sc_migration_gate_reason_ = reject_reason;
      const std::string line = std::string("[neon-depths] migration: gate: ") + reject_reason;
      push_log_line(line);
      godot::UtilityFunctions::print(to_godot_string(line));
    }
  }

  // colony-строка в лог — раз в волну мигрантов (а не каждый тик).
  {
    // M37-FIX-01: и население, и флаги нужд считаются по живым: мёртвый
    // остаётся в resident_effects_ с последним состоянием, и без фильтра
    // «starving» никогда не вернулся бы к нулю.
    std::int64_t starving = 0;
    std::int64_t dehydrated = 0;
    std::int64_t exhausted = 0;
    const std::size_t count =
        std::min(resident_effects_.size(), std::min(residents_.size(), resident_vitals_.size()));
    for (std::size_t i = 0; i < count; ++i) {
      if (resident_vitals_[i].dead) {
        continue;
      }
      const NeedEffects& effects = resident_effects_[i];
      if (effects.starving) {
        ++starving;
      }
      if (effects.dehydrated) {
        ++dehydrated;
      }
      if (effects.exhausted) {
        ++exhausted;
      }
    }
    std::string colony = "[neon-depths] colony: pop=";
    colony += std::to_string(living_count());
    colony += " migrants=" + std::to_string(sc_migrants_);
    colony += " starving=" + std::to_string(starving);
    colony += " dehydrated=" + std::to_string(dehydrated);
    colony += " exhausted=" + std::to_string(exhausted);
    godot::UtilityFunctions::print(to_godot_string(colony));
  }
}

// Один новый житель: свободный тайл рядом с центром, полные нужды, своё Body/
// Health, запись в WorkSystem. Векторы residents_/resident_vitals_/
// resident_effects_/worker_ids_ растут вместе, поэтому индексы воркеров не
// сдвигаются. Общий путь для волн миграции (M11-INT-06) и петиций (M13-INT-01).
bool NeonDepths::spawn_resident() {
  if (residents_.size() >= kPopulationCap) {
    return false;
  }
  const int cx = static_cast<int>(world_.size.x) / 2;
  const int cy = static_cast<int>(world_.size.y) / 2;
  const int surface = static_cast<int>(site_surface_z(params_));

  Vec3i tile{};
  bool found = false;
  const std::uint64_t noise = animal_noise(seed_, 700000u + clock_.tick + residents_.size() * 131u);
  for (int attempt = 0; attempt < 64 && !found; ++attempt) {
    const std::uint64_t pick = noise + static_cast<std::uint64_t>(attempt) * 7919u;
    const int side = static_cast<int>(pick % 4u);
    const int radius = 6 + static_cast<int>((pick >> 8u) % 18u); // 6..23 тайла
    int x = cx;
    int y = cy;
    if (side == 0) {
      x = cx + radius;
    } else if (side == 1) {
      x = cx - radius;
    } else if (side == 2) {
      y = cy + radius;
    } else {
      y = cy - radius;
    }
    const Vec3i candidate{
        static_cast<std::int16_t>(std::clamp(x, 0, static_cast<int>(world_.size.x) - 1)),
        static_cast<std::int16_t>(std::clamp(y, 0, static_cast<int>(world_.size.y) - 1)),
        static_cast<std::int16_t>(surface)};
    if (spawn_tile_free(candidate)) {
      tile = candidate;
      found = true;
    }
  }
  if (!found) {
    // Запасной путь: кольца вокруг центра, детерминированно.
    for (int ring = 1; ring <= 48 && !found; ++ring) {
      for (int dy = -ring; dy <= ring && !found; ++dy) {
        for (int dx = -ring; dx <= ring && !found; ++dx) {
          if (dx * dx + dy * dy > ring * ring) {
            continue;
          }
          const Vec3i candidate{static_cast<std::int16_t>(
                                    std::clamp(cx + dx, 0, static_cast<int>(world_.size.x) - 1)),
                                static_cast<std::int16_t>(
                                    std::clamp(cy + dy, 0, static_cast<int>(world_.size.y) - 1)),
                                static_cast<std::int16_t>(surface)};
          if (spawn_tile_free(candidate)) {
            tile = candidate;
            found = true;
          }
        }
      }
    }
  }
  if (!found) {
    return false;
  }

  Resident resident;
  resident.pos = tile;
  resident.needs = full_needs();
  residents_.push_back(resident);

  ResidentVitals vitals;
  vitals.body = body::build_body(showcase_body_plan());
  resident_vitals_.push_back(std::move(vitals));
  resident_effects_.push_back(NeedEffects{}); // сытый: флаги сброшены
  meal_until_.push_back(0);                   // M19-INT-01: ещё не ест
  // M32-INT-02: новый житель не заключён и не изгнан. resident_vitals_
  // зарезервирован до kPopulationCap в init_vitals(), поэтому push_back не
  // переаллоцирует и указатели очереди лечения остаются валидными.
  prison_until_.push_back(0);
  exiled_.push_back(false);
  last_attacker_.push_back(kNoEntity); // M34-INT-01: нового жителя не били
  last_attack_tick_.push_back(0);

  if (work_) {
    const EntityId worker = worker_registry_.create();
    (void)work_->add_worker(worker, tile);
    worker_ids_.push_back(worker);
  } else {
    // Инвариант «worker_ids_[i] ↔ residents_[i]» держим даже без WorkSystem.
    worker_ids_.push_back(kNoEntity);
  }
  ++sc_migrants_;
  return true;
}

// Убирает последнего жителя вместе с его телом/эффектами/воркером. Нужен для
// отрицательного population_delta петиции (M13-INT-01): инвариант векторов и
// индексы остальных жителей при этом сохраняются.
// M37-FIX-02: путь один — remove_resident_at(last), чтобы ушедший житель так же
// получал family_.on_death, чистку графа/кулдауна и коррекцию dialogue_index_,
// как при изгнании. Иначе его рёбра и память оставались в графе.
bool NeonDepths::remove_last_resident() {
  if (residents_.size() <= 1) {
    return false; // игрока не убираем
  }
  remove_resident_at(residents_.size() - 1);
  return true;
}

// --- M13-INT-01: погода и события колонии ---------------------------------

void NeonDepths::setup_weather() {
  WeatherConfig config;
  config.seed = seed_;
  weather_system_ = WeatherSystem(config);
  weather_system_.tick(clock_.tick); // состояние на текущий тик без ожидания

  event_generator_ = colony_events::EventGenerator{};
  event_generator_.set_seed(seed_);
  event_generator_.set_population(static_cast<std::uint32_t>(residents_.size()));
  event_generator_.set_wealth(0.5f);
  pending_event_ = colony_events::ColonyEvent{};
  pending_event_key_.clear();
  event_pending_ = false;
  event_log_.clear();
}

// Раз в игровые сутки: обновить входы генератора и, если повезёт, выдать
// петицию. Абсолютный день (tick / 1200) монотонен и годится для cooldown
// генератора; clock_.day сбрасывается каждый месяц и для этого не подходит.
// --- M47-MAIN-FIRE: огонь, дым, тепло, ожоги и молния ---------------------

void NeonDepths::setup_fire() {
  fire_.reset();
  fire_.set_seed(seed_ ^ 0x4649524534374Dull);
  fire_.set_smoke_gas(static_cast<DefId>(kShowcaseSmokeGasId));
  fire_.set_water_fluid(static_cast<DefId>(kSiteFluidWater));
  // Горюч только SiteMaterial::Wood; остальные 11 материалов — нулевые props.
  MaterialFireProps zero;
  for (std::uint16_t material = 1; material <= static_cast<std::uint16_t>(SiteMaterial::Clay);
       ++material) {
    if (material == static_cast<std::uint16_t>(SiteMaterial::Wood)) {
      continue;
    }
    fire_.set_material(material, zero);
  }
  MaterialFireProps wood;
  wood.ignition_k = kShowcaseFireWoodIgnitionK;
  wood.fuel = kShowcaseFireWoodFuelUnits;
  wood.burn_rate = kShowcaseFireWoodBurnRatePerS;
  wood.heat_dk_per_s = kShowcaseFireWoodHeatDkPerS;
  wood.flammability = kShowcaseFireWoodFlammability01;
  fire_.set_material(static_cast<DefId>(SiteMaterial::Wood), wood);

  FireOptions options;
  options.cooldown_dk_per_s = kShowcaseFireCooldownDkPerS;
  options.burn_hazard_repeat_ticks = kShowcaseFireBurnHazardRepeatTicks;
  fire_.set_options(options);
  const WeatherState& weather = weather_system_.state();
  fire_.set_wind(weather.wind_x, weather.wind_y);

  fire_cells_.clear();
  fire_burn_cooldown_.assign(residents_.size(), 0);
  sc_fire_ignitions_ = 0;
  sc_fire_burned_ = 0;
  sc_fire_collapses_ = 0;
  sc_fire_extinguished_ = 0;
  sc_fire_burns_ = 0;
  sc_fire_water_spent_ = 0;
  sc_fire_strikes_ = 0;
  fire_hotspot_x_ = -1;
  fire_hotspot_y_ = -1;
  fire_hotspot_z_ = -1;
  fire_log_burned_ = 0;
  fire_log_collapses_ = 0;
  fire_log_extinguished_ = 0;
  fire_log_dirty_ = false;
  next_fire_log_tick_ = 0;
  next_fire_dropped_log_tick_ = 0;
}

void NeonDepths::process_fire_events() {
  const auto mark_hotspot = [this](Vec3i pos) {
    fire_hotspot_x_ = pos.x;
    fire_hotspot_y_ = pos.y;
    fire_hotspot_z_ = pos.z;
  };
  for (const FireEvent& event : fire_.events()) {
    switch (event.kind) {
    case FireEventKind::Ignited:
      ++sc_fire_ignitions_;
      fire_cells_.insert(farm_key(event.pos.x, event.pos.y, event.pos.z));
      fire_log_dirty_ = true;
      mark_hotspot(event.pos);
      break;
    case FireEventKind::BurnHazard: {
      mark_hotspot(event.pos);
      if (fire_burn_cooldown_.size() < residents_.size()) {
        fire_burn_cooldown_.resize(residents_.size(), 0);
      }
      for (std::size_t i = 0; i < residents_.size(); ++i) {
        if (i >= resident_vitals_.size()) {
          continue;
        }
        ResidentVitals& vitals = resident_vitals_[i];
        if (vitals.dead) {
          continue;
        }
        const Vec3i& rp = residents_[i].pos;
        const int dx = static_cast<int>(rp.x) - static_cast<int>(event.pos.x);
        const int dy = static_cast<int>(rp.y) - static_cast<int>(event.pos.y);
        const int dz = static_cast<int>(rp.z) - static_cast<int>(event.pos.z);
        const int manhattan = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy) + (dz < 0 ? -dz : dz);
        if (manhattan > 1) {
          continue; // только тайл огня или 6-соседство
        }
        if (fire_burn_cooldown_[i] > clock_.tick) {
          continue;
        }
        DamageEvent damage;
        damage.target = kNoEntity;
        damage.part = 1; // торс: ожог не выбирает конечность
        damage.type = WoundType::Burn;
        damage.energy_j = kShowcaseFireBurnEnergyJ;
        damage.penetration = kShowcaseFireBurnPenetration;
        damage.from = event.pos;
        damage.tissue_layer = kNoTissueLayer;
        const body::DamageOutcome outcome =
            health_system_.apply_damage(vitals.body, vitals.health, damage, clock_.tick);
        if (outcome.applied) {
          ++sc_fire_burns_;
          fire_burn_cooldown_[i] = clock_.tick + kShowcaseFireBurnCooldownTicks;
        }
      }
      break;
    }
    case FireEventKind::BurnedOut:
      ++sc_fire_burned_;
      ++fire_log_burned_;
      fire_log_dirty_ = true;
      fire_cells_.erase(farm_key(event.pos.x, event.pos.y, event.pos.z));
      mark_hotspot(event.pos);
      break;
    case FireEventKind::Extinguished:
      ++sc_fire_extinguished_;
      ++fire_log_extinguished_;
      fire_log_dirty_ = true;
      fire_cells_.erase(farm_key(event.pos.x, event.pos.y, event.pos.z));
      break;
    case FireEventKind::Collapsed:
      ++sc_fire_collapses_;
      ++fire_log_collapses_;
      fire_log_dirty_ = true;
      mark_hotspot(event.pos);
      break;
    case FireEventKind::Count:
      break;
    }
  }
  fire_.clear_events();

  // Сводка пожара — не чаще раза в kShowcaseFireLogCooldownTicks тиков.
  if (fire_log_dirty_ && clock_.tick >= next_fire_log_tick_) {
    std::string line = "[neon-depths] пожар:";
    bool any = false;
    const auto add = [&line, &any](const char* label, std::int64_t value) {
      line += any ? ", " : " ";
      line += label;
      line += " ";
      line += std::to_string(value);
      any = true;
    };
    if (fire_.active_tiles() > 0) {
      add("горит", static_cast<std::int64_t>(fire_.active_tiles()));
    }
    if (fire_log_burned_ > 0) {
      add("выгорело", fire_log_burned_);
    }
    if (fire_log_collapses_ > 0) {
      add("обрушений", fire_log_collapses_);
    }
    if (fire_log_extinguished_ > 0) {
      add("потушено", fire_log_extinguished_);
    }
    if (any) {
      push_log_line(std::move(line));
      next_fire_log_tick_ = clock_.tick + kShowcaseFireLogCooldownTicks;
    }
    fire_log_burned_ = 0;
    fire_log_collapses_ = 0;
    fire_log_extinguished_ = 0;
    fire_log_dirty_ = false;
  }
  const std::uint32_t dropped = fire_.dropped_events();
  if (dropped > 0 && clock_.tick >= next_fire_dropped_log_tick_) {
    push_log_line("[neon-depths] пожар: очередь событий переполнена (" + std::to_string(dropped) +
                  ")");
    next_fire_dropped_log_tick_ = clock_.tick + kShowcaseFireLogCooldownTicks;
  }
}

void NeonDepths::maybe_fire_lightning() {
  if (clock_.tick_in_day != 0) {
    return;
  }
  const WeatherState& weather = weather_system_.state();
  if (weather.kind != WeatherKind::Storm) {
    return;
  }
  const auto day = static_cast<std::uint32_t>(clock_.tick / kTicksPerDay);
  const std::uint64_t hash = animal_noise(seed_, static_cast<std::uint64_t>(day));
  const double roll = static_cast<double>(hash >> 11u) * (1.0 / 9007199254740992.0);
  if (!(roll < kShowcaseFireLightningChancePerStormDay)) {
    return;
  }
  const int cx = static_cast<int>(world_.size.x) / 2;
  const int cy = static_cast<int>(world_.size.y) / 2;
  const int surface = static_cast<int>(site_surface_z(params_));
  if (surface < 0 || surface >= world_.size.z) {
    return;
  }
  struct Candidate {
    int distance = 0;
    int x = 0;
    int y = 0;
  };
  const int radius = kShowcaseFireLightningRadiusTiles;
  const int min_x = std::max(0, cx - radius);
  const int max_x = std::min(static_cast<int>(world_.size.x) - 1, cx + radius);
  const int min_y = std::max(0, cy - radius);
  const int max_y = std::min(static_cast<int>(world_.size.y) - 1, cy + radius);
  std::vector<Candidate> candidates;
  for (int y = min_y; y <= max_y; ++y) {
    for (int x = min_x; x <= max_x; ++x) {
      const int dx = x > cx ? x - cx : cx - x;
      const int dy = y > cy ? y - cy : cy - y;
      const int distance = dx > dy ? dx : dy; // Чебышёв
      if (distance > radius) {
        continue;
      }
      const Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                      static_cast<std::int16_t>(surface)};
      const Tile& tile = world_.at(pos);
      if (tile.material != static_cast<std::uint16_t>(SiteMaterial::Wood)) {
        continue;
      }
      if (fire_.burning(pos) || fire_.damp_water(world_, pos) > 0.0f) {
        continue;
      }
      candidates.push_back(Candidate{distance, x, y});
    }
  }
  std::sort(candidates.begin(), candidates.end(), [](const Candidate& lhs, const Candidate& rhs) {
    if (lhs.distance != rhs.distance) {
      return lhs.distance < rhs.distance;
    }
    if (lhs.x != rhs.x) {
      return lhs.x < rhs.x;
    }
    return lhs.y < rhs.y;
  });
  for (const Candidate& candidate : candidates) {
    const Vec3i pos{static_cast<std::int16_t>(candidate.x), static_cast<std::int16_t>(candidate.y),
                    static_cast<std::int16_t>(surface)};
    if (!fire_.ignite(world_, pos)) {
      continue;
    }
    ++sc_fire_strikes_;
    push_log_line("[neon-depths] молния: загорелось дерево (" + std::to_string(candidate.x) + ", " +
                  std::to_string(candidate.y) + ")");
    break;
  }
}

void NeonDepths::apply_saved_fire() {
  if (!loaded_fire_valid_) {
    return;
  }
  for (const SavedFireCell& row : loaded_fire_) {
    const Vec3i pos{row.x, row.y, row.z};
    if (!world_.in_bounds(pos)) {
      continue;
    }
    fire_.set_tile_fuel(world_, pos, row.fuel);
    const bool ok = fire_.ignite(world_, pos);
    fire_.set_tile_fuel(world_, pos, kNoTileFuel);
    if (ok) {
      fire_cells_.insert(farm_key(pos.x, pos.y, pos.z));
    }
  }
  // Восстановление ячеек — не событие сессии: очередь Ignited очищаем, чтобы
  // счётчики/hotspot нового мира остались нулевыми/ -1.
  fire_.clear_events();
}

void NeonDepths::clear_fire_smoke() {
  if (world_.size.x <= 0 || world_.size.y <= 0 || world_.size.z <= 0) {
    return;
  }
  const int chunks_x = (static_cast<int>(world_.size.x) + Chunk::SIZE - 1) / Chunk::SIZE;
  const int chunks_y = (static_cast<int>(world_.size.y) + Chunk::SIZE - 1) / Chunk::SIZE;
  const int chunks_z = (static_cast<int>(world_.size.z) + Chunk::SIZE - 1) / Chunk::SIZE;
  for (int cz = 0; cz < chunks_z; ++cz) {
    for (int cy = 0; cy < chunks_y; ++cy) {
      for (int cx = 0; cx < chunks_x; ++cx) {
        Chunk* chunk =
            world_.chunk(ChunkPos{static_cast<std::int16_t>(cx), static_cast<std::int16_t>(cy),
                                  static_cast<std::int16_t>(cz)});
        if (chunk == nullptr) {
          continue;
        }
        for (int i = 0; i < Chunk::TILE_COUNT; ++i) {
          Tile& tile = chunk->tiles[static_cast<std::size_t>(i)];
          if (tile.gas != kShowcaseSmokeGasId || tile.gas_conc == 0) {
            continue;
          }
          tile.gas = 0;
          tile.gas_conc = 0;
          const int lx = i & 15;
          const int ly = (i >> 4) & 15;
          const int lz = (i >> 8) & 15;
          const Vec3i pos{static_cast<std::int16_t>(cx * Chunk::SIZE + lx),
                          static_cast<std::int16_t>(cy * Chunk::SIZE + ly),
                          static_cast<std::int16_t>(cz * Chunk::SIZE + lz)};
          world_.mark_dirty(pos);
        }
      }
    }
  }
}

void NeonDepths::poll_colony_event() {
  const auto population = static_cast<std::uint32_t>(residents_.size());
  event_generator_.set_population(population);
  event_generator_.set_wealth(std::clamp(static_cast<float>(sc_food_stock_) / 2000.0f, 0.0f, 1.0f));
  const auto day = static_cast<std::uint32_t>(clock_.tick / kTicksPerDay);
  const std::optional<colony_events::ColonyEvent> event = event_generator_.poll(day);
  if (!event.has_value()) {
    return;
  }
  pending_event_ = *event;
  pending_event_.decision = colony_events::ColonyDecision::Pending;
  // ColonyEvent::text_key — string_view: владельца строки держим в члене,
  // иначе после load/копирования он указывал бы в никуда.
  pending_event_key_.assign(pending_event_.text_key.data(), pending_event_.text_key.size());
  pending_event_.text_key = pending_event_key_;
  event_pending_ = true;
  const std::string line = "[neon-depths] event: " + event_text_for(pending_event_);
  godot::UtilityFunctions::print(to_godot_string(line));
  set_io_message(line);
}

std::string NeonDepths::event_text_for(const colony_events::ColonyEvent& event) const {
  std::string text = colony_event_ru(event.kind);
  text += ": ";
  text += colony_reason_ru(event.text_key);
  text += " (день " + std::to_string(event.day);
  text += ", человек " + std::to_string(event.people);
  text += ", важность " + std::to_string(event.severity);
  if (event.faction != 0) {
    text += ", фракция " + std::to_string(event.faction);
  }
  text += ")";
  return text;
}

// Accept/Decline по текущей петиции: population_delta через spawn/remove,
// food_delta в склад (clamp 0..kFoodCap), репутация — только в лог. После
// применения pending очищается, решение попадает в event_log_ (последние 5).
void NeonDepths::resolve_colony_event(bool accept) {
  if (!event_pending_) {
    set_io_message("event: none");
    return;
  }
  const auto decision =
      accept ? colony_events::ColonyDecision::Accept : colony_events::ColonyDecision::Decline;
  const colony_events::EventEffects effects =
      colony_events::resolve_event(pending_event_, decision);

  std::int32_t population_applied = 0;
  if (effects.population_delta > 0) {
    for (std::int32_t i = 0; i < effects.population_delta; ++i) {
      if (!spawn_resident()) {
        break;
      }
      ++population_applied;
    }
  } else if (effects.population_delta < 0) {
    for (std::int32_t i = 0; i < -effects.population_delta; ++i) {
      if (!remove_last_resident()) {
        break;
      }
      --population_applied;
    }
  }
  if (effects.food_delta > 0) {
    const std::int64_t supplied = add_food(FoodBucket::Stored, effects.food_delta);
    sc_food_external_ += supplied;
  } else if (effects.food_delta < 0) {
    (void)take_food(-effects.food_delta);
  }

  std::string line = "[neon-depths] event resolved: ";
  line += colony_event_ru(pending_event_.kind);
  line += accept ? " — принято" : " — отклонено";
  line += std::string("; люди ") + (population_applied >= 0 ? "+" : "") +
          std::to_string(population_applied);
  line += std::string(", еда ") + (effects.food_delta >= 0 ? "+" : "") +
          std::to_string(effects.food_delta);
  line += ", репутация " + std::to_string(effects.reputation_delta);
  event_log_.push_back(line);
  if (event_log_.size() > 5) {
    event_log_.erase(event_log_.begin());
  }
  pending_event_ = colony_events::ColonyEvent{};
  pending_event_key_.clear();
  event_pending_ = false;
  godot::UtilityFunctions::print(to_godot_string(line));
  set_io_message(line);
}

void NeonDepths::step_residents() {
  for (std::size_t i = 1; i < residents_.size(); ++i) {
    // Мёртвый житель остаётся на месте (смерть не выкидывает его из вектора,
    // иначе съехали бы индексы воркеров и сейва).
    if (i < resident_vitals_.size() && resident_vitals_[i].dead) {
      continue;
    }
    // Истощённый (недосып в сильной полосе) не двигается (M11-INT-06).
    if (i < resident_effects_.size() && resident_effects_[i].exhausted) {
      continue;
    }
    // M19-INT-01: пока ест — стоит на месте.
    if (i < meal_until_.size() && meal_until_[i] > clock_.tick) {
      continue;
    }
    // M32-INT-02: заключённый и изгнанный не двигаются (позиция заморожена).
    if (i < prison_until_.size() && prison_until_[i] > clock_.tick) {
      continue;
    }
    if (i < exiled_.size() && exiled_[i]) {
      continue;
    }
    // Каждый житель шагает раз в 8 тиков (0.4 с при 20 Гц); шаг детерминирован
    // от номера тика, чтобы демо воспроизводилось по seed+тику.
    if ((clock_.tick + i) % 8u != 0u) {
      continue;
    }
    std::uint64_t noise = clock_.tick * 0x9E3779B97F4A7C15ull + i * 0xBF58476D1CE4E5B9ull;
    noise ^= noise >> 29u;
    const int direction = static_cast<int>(noise % 4u);
    Vec3i next = residents_[i].pos;
    switch (direction) {
    case 0:
      next.x = static_cast<std::int16_t>(next.x + 1);
      break;
    case 1:
      next.x = static_cast<std::int16_t>(next.x - 1);
      break;
    case 2:
      next.y = static_cast<std::int16_t>(next.y + 1);
      break;
    default:
      next.y = static_cast<std::int16_t>(next.y - 1);
      break;
    }
    if (!world_.in_bounds(next)) {
      continue;
    }
    const Tile& tile = world_.at(next);
    const bool walkable = tile.type == kTileTypeFloor || tile.type == kTileTypeEmpty;
    if (!walkable || (tile.liquid != 0 && tile.liquid_level > 0)) {
      continue; // не лезем в стену и в воду
    }
    residents_[i].pos = next;
  }
}

bool NeonDepths::dig(int x, int y, int z) {
  if (!demo_started_) {
    set_io_message("dig: demo not started");
    return false;
  }
  if (x < 0 || y < 0 || z < 0 || x >= world_.size.x || y >= world_.size.y || z >= world_.size.z) {
    set_io_message("dig: out of bounds");
    return false;
  }
  const Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                  static_cast<std::int16_t>(z)};
  Tile& tile = world_.at(pos);
  if (tile.type == kTileTypeEmpty && tile.liquid == 0 && tile.gas == 0) {
    set_io_message("dig: already empty");
    return false;
  }
  tile.type = kTileTypeEmpty;
  tile.liquid = 0;
  tile.liquid_level = 0;
  tile.gas = 0;
  tile.gas_conc = 0;
  world_.mark_dirty(pos);
  ++dig_count_;
  // M47-LOOP-01: прямой удар киркой игрока считается в sc_player_digs (шаг 1).
  ++sc_player_digs_;
  set_io_message("dug " + std::to_string(x) + "," + std::to_string(y) + "," + std::to_string(z) +
                 " #" + std::to_string(dig_count_));
  return true;
}

void NeonDepths::move_camera(int dx, int dy) {
  if (!demo_started_) {
    return;
  }
  const int cx = std::clamp(static_cast<int>(camera_.center.x) + dx, 0, world_.size.x - 1);
  const int cy = std::clamp(static_cast<int>(camera_.center.y) + dy, 0, world_.size.y - 1);
  camera_.center = Vec2f{static_cast<float>(cx), static_cast<float>(cy)};
  set_io_message("camera " + std::to_string(cx) + "," + std::to_string(cy));
}

// --- M12-MAIN-01: данные тайла для DF-интерфейса --------------------------

godot::Dictionary NeonDepths::get_tile_info(int x, int y, int z) const {
  godot::Dictionary info;
  info["x"] = static_cast<std::int64_t>(x);
  info["y"] = static_cast<std::int64_t>(y);
  info["z"] = static_cast<std::int64_t>(z);
  info["kind"] = to_godot_string("void");
  info["material"] = static_cast<std::int64_t>(0);
  info["liquid"] = static_cast<std::int64_t>(0);
  info["unit"] = false;
  info["desc"] = to_godot_string("вне мира");
  // M47-MAIN-FIRE: ключи огня/дыма/тепла есть во всех ветках.
  info["burning"] = false;
  info["fire_intensity"] = -1.0;
  info["fire_fuel"] = -1.0;
  info["smoke"] = static_cast<std::int64_t>(0);
  info["damp"] = 0.0;
  info["temperature_dk"] = static_cast<std::int64_t>(0);

  if (x < 0 || y < 0 || z < 0 || x >= world_.size.x || y >= world_.size.y || z >= world_.size.z) {
    return info;
  }
  const Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                  static_cast<std::int16_t>(z)};
  const Tile& tile = world_.at(pos);
  info["material"] = static_cast<std::int64_t>(tile.material);
  info["liquid"] = static_cast<std::int64_t>(tile.liquid);

  const bool fire_burning = fire_.burning(pos);
  const int smoke_conc = tile.gas == kShowcaseSmokeGasId ? static_cast<int>(tile.gas_conc) : 0;
  const float damp = fire_.damp_water(world_, pos);
  info["burning"] = fire_burning;
  info["fire_intensity"] = static_cast<double>(fire_burning ? fire_.intensity_at(pos) : -1.0f);
  info["fire_fuel"] = static_cast<double>(fire_burning ? fire_.fuel_at(pos) : -1.0f);
  info["smoke"] = static_cast<std::int64_t>(smoke_conc);
  info["damp"] = static_cast<double>(damp);
  info["temperature_dk"] = static_cast<std::int64_t>(tile.temperature_dk);
  std::string fire_suffix;
  const auto append_suffix = [&fire_suffix](const std::string& part) {
    if (!part.empty()) {
      if (!fire_suffix.empty()) {
        fire_suffix += ", ";
      }
      fire_suffix += part;
    }
  };
  const auto celsius =
      static_cast<long>(std::lround(static_cast<double>(tile.temperature_dk) / 10.0 - 273.15));
  if (fire_burning) {
    append_suffix("горит " + std::to_string(celsius) + "°C");
  } else if (tile.temperature_dk >= kFireBurnHazardDk) {
    append_suffix("горячо " + std::to_string(celsius) + "°C");
  }
  if (!fire_burning && smoke_conc > 0) {
    append_suffix("дым");
  }
  if (!fire_burning && damp > 0.0f) {
    append_suffix("мокро");
  }
  const auto with_fire_suffix = [&info, &fire_suffix]() {
    if (!fire_suffix.empty()) {
      std::string desc = to_std_string(info["desc"]);
      desc += ", ";
      desc += fire_suffix;
      info["desc"] = to_godot_string(desc);
    }
    return info;
  };

  // Юниты важнее зданий и террейна: тайл занят — показываем того, кто стоит.
  std::string unit_desc;
  bool unit = false;
  for (std::size_t i = 0; i < residents_.size() && !unit; ++i) {
    const Vec3i& resident = residents_[i].pos;
    if (resident.x != pos.x || resident.y != pos.y || resident.z != pos.z) {
      continue;
    }
    unit = true;
    const bool dead = i < resident_vitals_.size() && resident_vitals_[i].dead;
    if (dead) {
      unit_desc = "погибший житель";
    } else if (i == 0) {
      unit_desc = "игрок";
    } else {
      unit_desc = "житель";
    }
  }
  for (const Resident& raider : raiders_) {
    if (unit) {
      break;
    }
    if (raider.pos.x == pos.x && raider.pos.y == pos.y && raider.pos.z == pos.z) {
      unit = true;
      unit_desc = "рейдер";
    }
  }
  for (const Animal& tamed : tamed_animals_.animals()) {
    if (unit) {
      break;
    }
    if (tamed.pos.x != pos.x || tamed.pos.y != pos.y || tamed.pos.z != pos.z) {
      continue;
    }
    unit = true;
    switch (tamed.kind) {
    case AnimalKind::Goat:
      unit_desc = "коза";
      break;
    case AnimalKind::Chicken:
      unit_desc = "курица";
      break;
    case AnimalKind::Dog:
      unit_desc = "собака";
      break;
    case AnimalKind::Wolf:
    case AnimalKind::Count:
      unit_desc = "животное";
      break;
    }
  }
  for (const Venue& venue : culture_.venues()) {
    if (unit) {
      break;
    }
    if (venue.pos.x != pos.x || venue.pos.y != pos.y || venue.pos.z != pos.z) {
      continue;
    }
    unit = true;
    switch (venue.kind) {
    case VenueKind::Shrine:
      unit_desc = "храм";
      break;
    case VenueKind::Tavern:
      unit_desc = "таверна";
      break;
    case VenueKind::Art:
      unit_desc = "искусство";
      break;
    case VenueKind::Count:
      unit_desc = "культура";
      break;
    }
  }
  for (const WildAnimal& animal : animals_) {
    if (unit) {
      break;
    }
    if (!animal.alive || animal.pos.x != pos.x || animal.pos.y != pos.y || animal.pos.z != pos.z) {
      continue;
    }
    unit = true;
    if (animal.species == kSpeciesWolf) {
      unit_desc = "волк";
    } else if (animal.species == kSpeciesBoar) {
      unit_desc = "кабан";
    } else {
      unit_desc = "олень";
    }
  }
  info["unit"] = unit;
  if (unit) {
    info["kind"] = to_godot_string("unit");
    info["desc"] = to_godot_string(unit_desc);
    return with_fire_suffix();
  }

  // Здание витрины (маркеры props_: станки, лента, руины, угрозы).
  for (const DemoProp& prop : props_) {
    if (prop.pos.x != pos.x || prop.pos.y != pos.y || prop.pos.z != pos.z) {
      continue;
    }
    info["kind"] = to_godot_string("building");
    info["desc"] = to_godot_string("здание: " + prop.label);
    return with_fire_suffix();
  }

  // M27-INT-01: размеченная грядка важнее типа тайла (но ниже юнитов/зданий).
  if (farms_.count(farm_key(x, y, z)) != 0) {
    info["kind"] = to_godot_string("farm");
    info["desc"] = to_godot_string("ферма");
    return with_fire_suffix();
  }
  if (tile.liquid != 0 && tile.liquid_level > 0) {
    info["kind"] = to_godot_string("water");
    info["desc"] = to_godot_string("жидкость");
    return with_fire_suffix();
  }
  if (tile.material == static_cast<std::uint16_t>(SiteMaterial::Wood)) {
    info["kind"] = to_godot_string("tree");
    info["desc"] = to_godot_string("дерево");
    return with_fire_suffix();
  }
  if (material_is_ore(tile.material)) {
    info["kind"] = to_godot_string("ore");
    info["desc"] = to_godot_string(site_material_label(tile.material));
    return with_fire_suffix();
  }
  if (tile.type == kTileTypeDoor) {
    info["kind"] = to_godot_string("door");
    info["desc"] = to_godot_string("дверь");
    return with_fire_suffix();
  }
  if (tile.type == kTileTypeRamp) {
    info["kind"] = to_godot_string("ramp");
    info["desc"] = to_godot_string("лестница");
    return with_fire_suffix();
  }
  if (tile.type == kTileTypeWall) {
    info["kind"] = to_godot_string("wall");
    info["desc"] = to_godot_string(site_material_label(tile.material));
    return with_fire_suffix();
  }
  if (tile.type == kTileTypeFloor) {
    info["kind"] = to_godot_string("floor");
    if (z == site_surface_z(params_) &&
        tile.material == static_cast<std::uint16_t>(SiteMaterial::Soil)) {
      info["desc"] = to_godot_string("трава");
    } else if (tile.material == 0) {
      info["desc"] = to_godot_string("пол"); // построенный пол без материала
    } else {
      info["desc"] = to_godot_string(site_material_label(tile.material));
    }
    return with_fire_suffix();
  }
  info["kind"] = to_godot_string("empty");
  info["desc"] = to_godot_string("пустота");
  return with_fire_suffix();
}

void NeonDepths::set_cursor(int x, int y, int z) {
  cursor_x_ = x;
  cursor_y_ = y;
  cursor_z_ = z;
  cursor_set_ = true;
  const godot::Dictionary info = get_tile_info(x, y, z);
  std::string message = "cursor " + std::to_string(x) + "," + std::to_string(y) + "," +
                        std::to_string(z) + ": " + to_std_string(info["kind"]);
  set_io_message(std::move(message));
}

void NeonDepths::clear_cursor() {
  cursor_set_ = false;
  set_io_message("cursor cleared");
}

// --- M14-INT-01: назначения прямоугольником --------------------------------

int NeonDepths::designate_rect(int x0, int y0, int x1, int y1, int z, int kind) {
  if (!demo_started_ || !work_) {
    set_io_message("designate: demo not started");
    return 0;
  }
  if (kind < kDesignationDig || kind > kDesignationIgnite) {
    set_io_message("designate: bad kind " + std::to_string(kind));
    return 0;
  }
  if (z < 0 || z >= world_.size.z) {
    set_io_message("designate: z out of bounds");
    return 0;
  }
  const int raw_min_x = std::min(x0, x1);
  const int raw_max_x = std::max(x0, x1);
  const int raw_min_y = std::min(y0, y1);
  const int raw_max_y = std::max(y0, y1);
  // Прямоугольник целиком вне мира — 0 назначений (не сжимаем его в угол).
  if (raw_max_x < 0 || raw_min_x >= world_.size.x || raw_max_y < 0 || raw_min_y >= world_.size.y) {
    set_io_message("designate: rect outside world");
    return 0;
  }
  const int min_x = std::clamp(raw_min_x, 0, static_cast<int>(world_.size.x) - 1);
  const int max_x = std::clamp(raw_max_x, 0, static_cast<int>(world_.size.x) - 1);
  const int min_y = std::clamp(raw_min_y, 0, static_cast<int>(world_.size.y) - 1);
  const int max_y = std::clamp(raw_max_y, 0, static_cast<int>(world_.size.y) - 1);

  // M27-INT-01: ферма — не Job, а разметка грядок: проходимый поверхностный
  // тайл (floor/empty, без жидкости) попадает в farms_, а еду даёт созревшая
  // культура (M31-INT-01). Лимит 512 тайлов за вызов — как у назначений.
  if (kind == kDesignationFarm) {
    int farms_added = 0;
    std::size_t processed = 0;
    // Посев на нулевом тике сдвигается на 1: 0 — признак «не посеяно».
    const auto plant_tick = static_cast<std::uint32_t>(clock_.tick != 0u ? clock_.tick : 1u);
    for (int y = min_y; y <= max_y && processed < kDesignationRectLimit; ++y) {
      for (int x = min_x; x <= max_x && processed < kDesignationRectLimit; ++x) {
        ++processed;
        const Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                        static_cast<std::int16_t>(z)};
        const Tile& tile = world_.at(pos);
        if (tile.type != kTileTypeFloor && tile.type != kTileTypeEmpty) {
          continue; // грядка только на проходимом тайле
        }
        if (tile.liquid != 0 && tile.liquid_level > 0) {
          continue; // и не в воде
        }
        const std::uint32_t key = farm_key(x, y, z);
        if (farms_.insert(key).second) {
          // M31-INT-01: новая грядка сразу засевается — иначе первый день роста
          // пропал бы до следующей смены суток.
          CropState& crop = crops_[key];
          (void)plant_crop(crop, plant_tick);
          ++farms_added;
        }
      }
    }
    std::string message = "designate farm ";
    message += std::to_string(max_x - min_x + 1) + "x" + std::to_string(max_y - min_y + 1) + ": " +
               std::to_string(farms_added) + " farms (total " + std::to_string(farms_.size()) + ")";
    if (processed >= kDesignationRectLimit) {
      message += " (limit " + std::to_string(kDesignationRectLimit) + ")";
    }
    set_io_message(message);
    // M47-MAIN-BALANCE: число грядок сразу влияет на потребность в фермерах;
    // пересчитываем раскладку, чтобы статус не ждал смены суток.
    update_labor();
    return farms_added;
  }

  const std::size_t rect_area =
      static_cast<std::size_t>(max_x - min_x + 1) * static_cast<std::size_t>(max_y - min_y + 1);

  // M47-MAIN-FIRE (D-010): kind 8 — тушить. 2 воды за горящий тайл (тушит и
  // оставляет damp 1.0), 6 воды за негорящее дерево (damp 6.0), не-дерево
  // пропускается без списания; нехватка воды — отказ без частичного списания.
  if (kind == kDesignationDouse) {
    int watered = 0;
    std::int64_t water_spent = 0;
    std::size_t processed = 0;
    bool stopped_for_water = false;
    for (int y = min_y; y <= max_y && processed < kDesignationRectLimit && !stopped_for_water;
         ++y) {
      for (int x = min_x; x <= max_x && processed < kDesignationRectLimit; ++x) {
        ++processed;
        const Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                        static_cast<std::int16_t>(z)};
        const Tile& tile = world_.at(pos);
        const bool burning = fire_.burning(pos);
        const bool is_wood = tile.material == static_cast<std::uint16_t>(SiteMaterial::Wood);
        if (!burning && !is_wood) {
          continue;
        }
        if (!burning && fire_.damp_water(world_, pos) >= kShowcaseFireDouseSkipDamp) {
          continue; // повторный полив мокрого дерева пропускается без списания
        }
        const std::int64_t need =
            burning ? kShowcaseFireDouseBurningWater : kShowcaseFireDouseStripWater;
        if (sc_water_stock_ < need) {
          set_io_message("designate douse: not enough water (need " + std::to_string(need) +
                         ", have " + std::to_string(sc_water_stock_) + ")");
          stopped_for_water = true;
          break;
        }
        const DouseResult result = fire_.douse_with_result(world_, pos, static_cast<float>(need));
        if (result == DouseResult::Ok) {
          sc_water_stock_ -= need;
          sc_fire_water_spent_ += need;
          water_spent += need;
          ++watered;
        }
      }
    }
    process_fire_events();
    if (stopped_for_water) {
      return watered;
    }
    if (watered == 0) {
      set_io_message("designate douse: no targets");
      return 0;
    }
    std::string message = "designate douse: " + std::to_string(watered) + " tiles, water -" +
                          std::to_string(water_spent) + " (left " +
                          std::to_string(sc_water_stock_) + ")";
    if (processed >= kDesignationRectLimit && rect_area > kDesignationRectLimit) {
      message += " (limit " + std::to_string(kDesignationRectLimit) + ")";
    }
    set_io_message(message);
    return watered;
  }

  // M47-MAIN-FIRE: kind 9 — поджечь. Зажигаются только деревья (Wood);
  // мокрые и уже горящие пропускаются молча, вода/склад не тратятся.
  if (kind == kDesignationIgnite) {
    int ignited = 0;
    std::size_t processed = 0;
    for (int y = min_y; y <= max_y && processed < kDesignationRectLimit; ++y) {
      for (int x = min_x; x <= max_x && processed < kDesignationRectLimit; ++x) {
        ++processed;
        const Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                        static_cast<std::int16_t>(z)};
        const Tile& tile = world_.at(pos);
        if (tile.material != static_cast<std::uint16_t>(SiteMaterial::Wood)) {
          continue;
        }
        if (fire_.burning(pos) || fire_.damp_water(world_, pos) > 0.0f) {
          continue;
        }
        if (fire_.ignite(world_, pos)) {
          ++ignited;
        }
      }
    }
    process_fire_events();
    if (ignited == 0) {
      set_io_message("designate ignite: no targets");
      return 0;
    }
    std::string message = "designate ignite: " + std::to_string(ignited) + " trees";
    if (processed >= kDesignationRectLimit && rect_area > kDesignationRectLimit) {
      message += " (limit " + std::to_string(kDesignationRectLimit) + ")";
    }
    set_io_message(message);
    return ignited;
  }

  // M15-INT-01/M23-INT-01: стена — 2 камня, дверь/пол/лестница — 1 камень;
  // снос возвращает материалы по спецификации (2 камня, как и раньше).
  work::BuildSpec build_spec;
  if (kind == kDesignationBuild) {
    build_spec.tile_type = kTileTypeWall;
    build_spec.item = kStoneDefId;
    build_spec.item_count = kBuildWallStoneCost;
  } else if (kind == kDesignationDoor) {
    build_spec.tile_type = kTileTypeDoor;
    build_spec.item = kStoneDefId;
    build_spec.item_count = kBuildVariantStoneCost;
  } else if (kind == kDesignationFloor) {
    build_spec.tile_type = kTileTypeFloor;
    build_spec.item = kStoneDefId;
    build_spec.item_count = kBuildVariantStoneCost;
  } else if (kind == kDesignationRamp) {
    build_spec.tile_type = kTileTypeRamp;
    build_spec.item = kStoneDefId;
    build_spec.item_count = kBuildVariantStoneCost;
  } else if (kind == kDesignationRemove) {
    build_spec.item = kStoneDefId;
    build_spec.item_count = kBuildWallStoneCost;
  }

  int created = 0;
  std::size_t processed = 0;
  int burning_skipped = 0;
  for (int y = min_y; y <= max_y && processed < kDesignationRectLimit; ++y) {
    for (int x = min_x; x <= max_x && processed < kDesignationRectLimit; ++x) {
      ++processed;
      const Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                      static_cast<std::int16_t>(z)};
      // M47-MAIN-FIRE: копать/рубить горящий тайл нельзя — задание не
      // создаётся, в io-итог идёт «(burning skipped: K)». По выгоревшему
      // (пустота) поведение прежнее.
      if ((kind == kDesignationDig || kind == kDesignationChop) && fire_.burning(pos)) {
        ++burning_skipped;
        continue;
      }
      JobId job = 0;
      bool is_new = false;
      switch (kind) {
      case kDesignationDig:
        // M47-LOOP-01 (ревью): add_dig/add_build на уже размеченный тайл
        // возвращает существующий JobId; повторный клик не новый приказ и не
        // должен растить счётчики/шаги обучения.
        is_new = work_->designation_at(work::DesignationKind::Dig, pos) == 0;
        job = work_->add_dig(pos);
        break;
      case kDesignationChop:
        is_new = work_->designation_at(work::DesignationKind::Chop, pos) == 0;
        job = work_->add_chop(pos);
        break;
      case kDesignationBuild:
      case kDesignationDoor:
      case kDesignationFloor:
      case kDesignationRamp:
        is_new = work_->designation_at(work::DesignationKind::Build, pos) == 0;
        job = work_->add_build(pos, build_spec);
        break;
      case kDesignationRemove:
        is_new = work_->designation_at(work::DesignationKind::Remove, pos) == 0;
        job = work_->add_remove(pos, build_spec);
        break;
      default:
        break;
      }
      if (job != 0 && is_new) {
        ++created;
        // M47-MAIN-WORK: новый Job создан именно сейчас; повторная разметка
        // (is_new == false) и возврат Blocked/Unreachable в очередь сюда не
        // попадают и счётчик не увеличивают.
        ++sc_jobs_created_;
      }
    }
  }

  const char* kind_name = "dig";
  if (kind == kDesignationChop) {
    kind_name = "chop";
  } else if (kind == kDesignationBuild) {
    kind_name = "build";
  } else if (kind == kDesignationRemove) {
    kind_name = "remove";
  } else if (kind == kDesignationDoor) {
    kind_name = "door";
  } else if (kind == kDesignationFloor) {
    kind_name = "floor";
  } else if (kind == kDesignationRamp) {
    kind_name = "ramp";
  }
  // M47-LOOP-01: счётчики приказов игрока (копать/строить) для обучения.
  if (kind == kDesignationDig) {
    sc_player_digs_ += created;
  } else if (kind == kDesignationBuild || kind == kDesignationDoor || kind == kDesignationFloor ||
             kind == kDesignationRamp) {
    sc_player_builds_ += created;
  }
  std::string message = "designate ";
  message += kind_name;
  message += " " + std::to_string(max_x - min_x + 1) + "x" + std::to_string(max_y - min_y + 1) +
             ": " + std::to_string(created);
  message += " jobs";
  if (processed >= kDesignationRectLimit && rect_area > kDesignationRectLimit) {
    message += " (limit " + std::to_string(kDesignationRectLimit) + ")";
  }
  if (burning_skipped > 0) {
    message += " (burning skipped: " + std::to_string(burning_skipped) + ")";
  }
  set_io_message(message);
  return created;
}

void NeonDepths::toggle_raid() {
  raid_active_ = !raid_active_;
  if (raid_active_) {
    // M25-INT-01: цель «Пережить рейд» считается от начала текущего рейда.
    raid_happened_ = true;
    raid_start_tick_ = clock_.tick;
    // M47-LOOP-01: каждый рейд даёт не больше +1 к sc_raid_survived.
    raid_survived_credited_ = false;
    // M38-COMBAT-01: новый налёт — все рейдеры целые. assign держит здоровье
    // параллельным raiders_ и после паузы/отмены (рейдеров могло не остаться).
    raider_health_.assign(raiders_.size(), kRaiderMaxHealth);
  }
  set_io_message(raid_active_ ? "raid started" : "raid cancelled");
}

std::int64_t NeonDepths::get_tick() const {
  return static_cast<std::int64_t>(clock_.tick);
}

void NeonDepths::draw_frame(int width, int height, int z) {
  const int columns = std::clamp(width, 1, kMaxFrameWidth);
  const int lines = std::clamp(height, 1, kMaxFrameHeight);
  Camera camera = camera_;
  camera.z = static_cast<std::int16_t>(std::clamp(z, 0, 32767));
  renderer_.render(world_, camera, columns, lines, snapshot_);
}

godot::String NeonDepths::get_frame(int width, int height, int z) {
  draw_frame(width, height, z);
  const GlyphBuffer& buffer = renderer_.buffer();
  const int columns = buffer.width();
  const int lines = buffer.height();
  std::string text;
  text.reserve(static_cast<std::size_t>(columns + 1) * static_cast<std::size_t>(lines));
  for (int y = 0; y < lines; ++y) {
    for (int x = 0; x < columns; ++x) {
      // M12-MAIN-01: DF-символы (♠ ≈ ☺ ☻) в plain-кадре заменяются ASCII.
      text.push_back(glyph_ascii_fallback(buffer.at(x, y).glyph));
    }
    text.push_back('\n');
  }
  return to_godot_string(text);
}

godot::String NeonDepths::get_frame_bbcode(int width, int height, int z) {
  draw_frame(width, height, z);
  const GlyphBuffer& buffer = renderer_.buffer();
  const int columns = buffer.width();
  const int lines = buffer.height();
  if (columns <= 0 || lines <= 0) {
    return godot::String();
  }

  std::string text;
  text.reserve(static_cast<std::size_t>(columns) * 32u * static_cast<std::size_t>(lines));
  // Курсор рисуем фоном прямо в кадре: отдельный ColorRect в UI смещался
  // относительно глифов из-за метрик RichTextLabel.
  const int cursor_col =
      cursor_set_ ? static_cast<int>(cursor_x_) - static_cast<int>(camera_.center.x) + columns / 2
                  : -1;
  const int cursor_row =
      cursor_set_ ? static_cast<int>(cursor_y_) - static_cast<int>(camera_.center.y) + lines / 2
                  : -1;
  const bool cursor_on_slice = cursor_set_ && static_cast<int>(cursor_z_) == z;
  for (int y = 0; y < lines; ++y) {
    // Подряд идущие глифы одного цвета пишем одной парой тегов: кадр 120x40
    // остаётся в единицах килобайт вместо сотен.
    std::uint8_t run = buffer.at(0, y).fg;
    append_bbcode_color(text, run);
    for (int x = 0; x < columns; ++x) {
      const GlyphInstance& glyph = buffer.at(x, y);
      if (glyph.fg != run) {
        text += "[/color]";
        run = glyph.fg;
        append_bbcode_color(text, run);
      }
      const bool cursor_cell = cursor_on_slice && x == cursor_col && y == cursor_row;
      if (cursor_cell) {
        text += "[bgcolor=#5555aa]";
      }
      // M12-MAIN-01: DF-символы отдаём многобайтовым UTF-8 (без маски 0x7F),
      // иначе ♠/≈/☺/☻ терялись бы до ASCII.
      append_glyph_utf8(text, glyph.glyph);
      if (cursor_cell) {
        text += "[/bgcolor]";
      }
    }
    text += "[/color]\n";
  }
  return to_godot_string(text);
}

godot::Dictionary NeonDepths::get_status() const {
  godot::Dictionary status;
  status["tick"] = static_cast<std::int64_t>(clock_.tick);
  status["tick_hz"] = static_cast<std::int64_t>(kTickHz);
  status["tick_in_day"] = static_cast<std::int64_t>(clock_.tick_in_day);
  status["day"] = static_cast<std::int64_t>(clock_.day);
  status["month"] = static_cast<std::int64_t>(clock_.month);
  status["year"] = static_cast<std::int64_t>(clock_.year);
  status["seed"] = static_cast<std::int64_t>(seed_);
  status["demo_started"] = demo_started_;
  status["world_x"] = static_cast<std::int64_t>(world_.size.x);
  status["world_y"] = static_cast<std::int64_t>(world_.size.y);
  status["world_z"] = static_cast<std::int64_t>(world_.size.z);
  status["surface_z"] = static_cast<std::int64_t>(site_surface_z(params_));
  status["camera_x"] = static_cast<std::int64_t>(camera_.center.x);
  status["camera_y"] = static_cast<std::int64_t>(camera_.center.y);
  status["dig_count"] = dig_count_;
  status["io"] = to_godot_string(io_message_);

  double hunger = 0.0;
  double thirst = 0.0;
  double sleep = 0.0;
  double stress = 0.0;
  for (const Resident& resident : residents_) {
    hunger += need_value(resident.needs, NeedKind::Hunger);
    thirst += need_value(resident.needs, NeedKind::Thirst);
    sleep += need_value(resident.needs, NeedKind::Sleep);
    stress += resident.mood.stress;
  }
  const double count = residents_.empty() ? 1.0 : static_cast<double>(residents_.size());
  status["sc_hunger"] = static_cast<double>(hunger / count);
  status["sc_thirst"] = static_cast<double>(thirst / count);
  status["sc_sleep"] = static_cast<double>(sleep / count);
  status["sc_stress"] = static_cast<double>(stress / count);
  if (power_system_) {
    const PowerSystemReport& power = power_system_->report();
    status["sc_power_gen"] = static_cast<double>(power.generation_w);
    status["sc_power_demand"] = static_cast<double>(power.demand_w);
    status["sc_power_served"] = static_cast<double>(power.served_w);
    const double battery_pct =
        power.battery_capacity_j > 0.0f
            ? 100.0 * static_cast<double>(power.battery_charge_j / power.battery_capacity_j)
            : 0.0;
    status["sc_battery_pct"] = battery_pct;
  }
  if (mining_system_) {
    const mining::MiningSystem::Stats& mined = mining_system_->stats();
    status["sc_mined_items"] = static_cast<std::int64_t>(mined.produced_items);
    status["sc_mined_litres"] = static_cast<double>(mined.produced_litres);
    status["sc_mining_working"] = static_cast<std::int64_t>(mined.working);
  }
  if (belts_) {
    status["sc_belt_items"] = static_cast<std::int64_t>(belts_->stats().units);
  }
  if (work_) {
    status["sc_jobs"] = static_cast<std::int64_t>(work_->job_count());
    // M47-LOOP-01: собственный счётчик завершённых заданий сохраняется в v14
    // (work_->completed_count() после load пересоздаётся с нуля).
    status["sc_completed_jobs"] = sc_completed_jobs_;
    // M47-MAIN-WORK: фактически созданные назначения игрока (без showcase).
    status["sc_jobs_created"] = sc_jobs_created_;
    // M47-MAIN-WORK: застрявшие назначения для UI (M47-UI-WORKSTATUS).
    // Blocked-работы отпущены на доску как open (assignee == kNoEntity),
    // поэтому их видно через query; state/blocked уточняем в WorkSystem.
    // sc_jobs_blocked — Blocked/Materials (без Unreachable), sc_jobs_unreachable
    // — Blocked/Unreachable; множества не пересекаются.
    std::int64_t blocked_jobs = 0;
    std::int64_t unreachable_jobs = 0;
    if (job_board_) {
      std::vector<JobId> open_jobs;
      job_board_->query(JobKind::Count, 0, JobRegion{}, open_jobs);
      for (const JobId id : open_jobs) {
        const work::Designation* designation = work_->designation(id);
        if (designation == nullptr || designation->state != work::DesignationState::Blocked) {
          continue;
        }
        if (designation->blocked == work::BlockReason::Unreachable) {
          ++unreachable_jobs;
        } else {
          ++blocked_jobs;
        }
      }
    }
    status["sc_jobs_blocked"] = blocked_jobs;
    status["sc_jobs_unreachable"] = unreachable_jobs;
    // M14-INT-01: открытые назначения (dig/chop/build/remove) и лимит
    // прямоугольника за один вызов designate_rect.
    status["sc_designations"] = static_cast<std::int64_t>(work_->job_count());
  }
  status["designation_limit"] = static_cast<std::int64_t>(kDesignationRectLimit);

  // --- M15-INT-01: склад камня/дерева и цена стены ------------------------
  status["sc_stone"] = static_cast<std::int64_t>(stockpile_.count_of(kStoneDefId));
  status["sc_wood"] = static_cast<std::int64_t>(stockpile_.count_of(kWoodDefId));
  status["sc_build_cost"] = static_cast<std::int64_t>(kBuildWallStoneCost);

  // --- M19-INT-01: обедающие и могилы -------------------------------------
  std::int64_t eating = 0;
  for (const Tick until : meal_until_) {
    if (until > clock_.tick) {
      ++eating;
    }
  }
  status["sc_eating"] = eating;
  status["sc_graves"] = sc_graves_;
  // M27-INT-01: разметка грядок; M31-INT-01: сколько культур зрелых и погибших.
  status["sc_farms"] = static_cast<std::int64_t>(farms_.size());
  std::int64_t mature_crops = 0;
  std::int64_t dead_crops = 0;
  double crop_growth_sum = 0.0;
  for (const auto& entry : crops_) {
    if (entry.second.mature) {
      ++mature_crops;
    }
    if (entry.second.dead) {
      ++dead_crops;
    }
    crop_growth_sum += static_cast<double>(entry.second.growth);
  }
  status["sc_crops"] = static_cast<std::int64_t>(crops_.size());
  status["sc_crops_mature"] = mature_crops;
  status["sc_crops_dead"] = dead_crops;
  status["sc_crop_growth"] =
      crops_.empty() ? 0.0 : crop_growth_sum / static_cast<double>(crops_.size());

  // --- M22-INT-01: семьи и дети -------------------------------------------
  status["sc_families"] = static_cast<std::int64_t>(family_.married_count());
  status["sc_children"] = static_cast<std::int64_t>(family_.child_count());
  status["sc_births"] = sc_births_;
  // M32-SAVE-05: размер графа отношений и число беременных пар (sidecar v9).
  status["sc_relationship_edges"] = static_cast<std::int64_t>(relations_.edge_count());
  // M36-INT-01: память ссор/помощи в графе; без событий только убывает.
  sc_relationship_memories_ = static_cast<std::int64_t>(relations_.memory_entries());
  status["sc_relationship_memories"] = sc_relationship_memories_;
  std::int64_t pregnancies = 0;
  for (const Marriage& marriage : family_.marriages()) {
    if (marriage.pregnant()) {
      ++pregnancies;
    }
  }
  status["sc_pregnancies"] = pregnancies;

  // --- M25-INT-01 / M47-LOOP-01: цели 10+4, обучение 7 шагов, сложность ----
  godot::Array goal_keys;
  godot::Array goal_progress;
  godot::Array goal_target;
  godot::Array goal_done;
  godot::Array milestone_text;
  godot::Array milestone_done;
  std::int64_t core_done = 0;
  for (std::size_t i = 0; i < kGoalCount; ++i) {
    goal_keys.push_back(to_godot_string(std::string(kGoalKeys[i])));
    goal_progress.push_back(goal_progress_[i]);
    goal_target.push_back(kGoalTargets[i]);
    goal_done.push_back(goal_done_[i]);
    if (i < kGoalCountCore) {
      const std::string title = localized_text(std::string("goal.") + kGoalKeys[i] + ".title");
      milestone_text.push_back(to_godot_string(title));
      milestone_done.push_back(goal_done_[i]);
      if (goal_done_[i]) {
        ++core_done;
      }
    }
  }
  status["goal_keys"] = goal_keys;
  status["goal_progress"] = goal_progress;
  status["goal_target"] = goal_target;
  status["goal_done"] = goal_done;
  status["goal_core_count"] = static_cast<std::int64_t>(kGoalCountCore);
  status["goal_current_index"] = goal_current_index_;
  status["goal_notice_seq"] = goal_notice_seq_;

  godot::Array tutorial_keys;
  godot::Array tutorial_progress;
  godot::Array tutorial_target;
  godot::Array tutorial_done;
  for (std::size_t i = 0; i < kTutorialStepCount; ++i) {
    tutorial_keys.push_back(to_godot_string(std::string(kTutorialKeys[i])));
    tutorial_progress.push_back(tutorial_progress_[i]);
    tutorial_target.push_back(kTutorialTargets[i]);
    tutorial_done.push_back(tutorial_done_[i]);
  }
  status["tutorial_keys"] = tutorial_keys;
  status["tutorial_progress"] = tutorial_progress;
  status["tutorial_target"] = tutorial_target;
  status["tutorial_done"] = tutorial_done;
  status["tutorial_step"] = tutorial_step_;
  status["tutorial_enabled"] = tutorial_enabled_;
  status["tutorial_done_count"] = tutorial_done_count_;

  status["sc_player_digs"] = sc_player_digs_;
  status["sc_player_builds"] = sc_player_builds_;
  status["sc_built_tiles"] = sc_built_tiles_;
  status["sc_raid_survived"] = sc_raid_survived_;

  status["difficulty_index"] = static_cast<std::int64_t>(difficulty_index_);
  status["difficulty"] = to_godot_string(std::string(difficulty_preset().name));
  status["language"] = to_godot_string(language_);

  // Старые ключи-алиасы 10 основных целей (обратная совместимость панелей).
  status["milestone_text"] = milestone_text;
  status["milestone_done"] = milestone_done;
  status["sc_milestones_done"] = core_done;

  godot::Array positions;
  for (const Resident& resident : residents_) {
    positions.push_back(godot::Vector3i(resident.pos.x, resident.pos.y, resident.pos.z));
  }
  status["residents"] = positions;

  godot::Array raiders;
  for (const Resident& raider : raiders_) {
    raiders.push_back(godot::Vector3i(raider.pos.x, raider.pos.y, raider.pos.z));
  }
  status["raiders"] = raiders;

  // Счётчики витрины: residents/raiders/props считаются по размерам векторов,
  // остальные — один раз при rebuild_world.
  status["sc_residents"] = static_cast<std::int64_t>(residents_.size());
  status["sc_raiders"] = static_cast<std::int64_t>(raiders_.size());
  // M38-COMBAT-01: убитых рейдеров за сессию (жители дают сдачи).
  status["sc_raiders_killed"] = sc_raiders_killed_;
  status["sc_raid"] = raid_active_;
  status["sc_props"] = static_cast<std::int64_t>(props_.size());
  status["sc_ore"] = static_cast<std::int64_t>(sc_ore_);
  status["sc_water"] = static_cast<std::int64_t>(sc_water_);
  status["sc_ruins"] = static_cast<std::int64_t>(sc_ruins_);
  status["sc_loot"] = static_cast<std::int64_t>(sc_loot_);
  status["sc_power"] = static_cast<std::int64_t>(sc_power_);
  status["sc_machines"] = static_cast<std::int64_t>(sc_machines_);
  status["sc_belts"] = static_cast<std::int64_t>(sc_belts_);

  // --- M11-INT-01: здоровье, история, торговля -----------------------------
  const float closed_size = medical_system_.params().closed_wound_size_m;
  std::int64_t wounded = 0;
  double blood_sum = 0.0;
  for (const ResidentVitals& vitals : resident_vitals_) {
    if (vitals.dead) {
      continue; // мёртвый в среднее здоровье не входит (0 крови)
    }
    blood_sum += static_cast<double>(vitals.health.blood);
    if (has_open_wound(vitals.health, closed_size)) {
      ++wounded;
    }
  }
  const double resident_total = residents_.empty() ? 1.0 : static_cast<double>(residents_.size());
  status["sc_wounded"] = wounded;
  status["sc_treated"] = sc_treated_;
  status["sc_deaths"] = sc_deaths_;
  // Средний остаток крови 0..1 по всем жителям; смерть тянет среднее вниз.
  status["sc_health_avg"] = blood_sum / resident_total;

  // --- M32-INT-02: правосудие и очередь лечения ---------------------------
  status["sc_justice_cases"] = static_cast<std::int64_t>(justice_.case_count());
  status["sc_verdicts"] = sc_verdicts_;
  // M34-INT-01: дела Murder, заведённые по смерти жителя от волка/рейдера.
  status["sc_murders"] = sc_murders_;
  std::int64_t prisoners = 0;
  for (const Tick until : prison_until_) {
    if (until > clock_.tick) {
      ++prisoners;
    }
  }
  status["sc_prisoners"] = prisoners;
  status["sc_exiled"] = sc_exiled_;
  // M37-FIX-02: дела, которые restore_case отверг при load (видно, что дело
  // потеряно, а не «тихо исчезло»).
  status["sc_justice_restore_failures"] = sc_justice_restore_failures_;
  status["sc_treatment_queue"] = static_cast<std::int64_t>(treatment_queue_.size());
  // Синоним для acceptance задачи (M32-INT-02): очередь лечения.
  status["sc_queued"] = static_cast<std::int64_t>(treatment_queue_.size());

  status["history_events"] = static_cast<std::int64_t>(history_.stats.total_events);
  status["history_years"] = static_cast<std::int64_t>(history_years_);
  status["history_factions"] = static_cast<std::int64_t>(history_.stats.factions);
  status["history_settlements"] = static_cast<std::int64_t>(history_.stats.settlements);
  status["history_wars"] = static_cast<std::int64_t>(history_.stats.wars_started);
  status["history_plagues"] = static_cast<std::int64_t>(history_.stats.plagues);
  godot::Array recent_history;
  const std::size_t recent_limit = 5;
  const std::size_t recent_first =
      history_.events.size() > recent_limit ? history_.events.size() - recent_limit : 0;
  for (std::size_t i = recent_first; i < history_.events.size(); ++i) {
    const HistoryEvent& event = history_.events[i];
    std::string line = "y" + std::to_string(event.year) + " ";
    line += history_event_kind_name(event.kind);
    if (event.a != 0) {
      line += " f" + std::to_string(event.a);
    }
    if (event.b != 0) {
      line += " vs f" + std::to_string(event.b);
    }
    recent_history.push_back(to_godot_string(line));
  }
  status["history_recent"] = recent_history;

  status["trade_caravans"] = static_cast<std::int64_t>(trade_system_.caravan_count());
  status["trade_contracts"] = static_cast<std::int64_t>(trade_system_.contract_count());
  status["trade_days"] = static_cast<std::int64_t>(trade_days_);
  // M38-TRADE-01: караванная статистика сессии.
  status["sc_caravans"] = sc_caravans_;
  status["sc_trade_food"] = sc_trade_food_;
  status["sc_trade_stone"] = sc_trade_stone_;

  // --- M11-INT-04: приёмник ленты и плавка --------------------------------
  status["sc_stock_ore"] = sc_stock_ore_;
  status["sc_stock_bars"] = sc_stock_bars_;
  status["sc_bars_smelted"] = sc_bars_smelted_;
  status["sc_smelt_waste"] = sc_smelt_waste_;
  status["sc_smelters"] = sc_smelters_;

  // --- M11-INT-05: дикая фауна --------------------------------------------
  std::int64_t living_animals = 0;
  std::int64_t living_wolves = 0;
  for (const WildAnimal& animal : animals_) {
    if (!animal.alive) {
      continue;
    }
    ++living_animals;
    if (animal.species == kSpeciesWolf) {
      ++living_wolves;
    }
  }
  status["sc_animals"] = living_animals + sc_animals_; // дикие + домашние
  status["sc_wild"] = living_animals;
  status["sc_wolves"] = living_wolves;
  status["sc_animal_attacks"] = sc_animal_attacks_;
  // M32-INT-03: домашние животные (приручение) и культура (бонус/праздники).
  status["sc_tamed"] = sc_tamed_;
  // M34-INT-01: продукция коз/кур за сессию (единицы, не запас).
  status["sc_milk"] = sc_milk_;
  status["sc_eggs"] = sc_eggs_;
  status["sc_animal_births"] = sc_animal_births_;
  status["sc_culture_bonus"] = sc_culture_bonus_;
  status["sc_festivals"] = sc_festivals_;
  // M42-INT-01 / M47-MAIN-BALANCE: выпас скота (животное × сутки) и оплаченное
  // содержание культуры (только еда, D-013). Оба — статистика сессии.
  status["sc_grazed"] = sc_grazed_;
  status["sc_culture_upkeep"] = sc_culture_upkeep_;
  // D-020: перенесённый долг содержания и счётчики закрытия/открытия мест.
  status["sc_culture_upkeep_debt"] = sc_culture_upkeep_debt_;
  status["sc_culture_opened"] = sc_culture_opened_;
  status["sc_culture_closed"] = sc_culture_closed_;
  const std::int64_t culture_upkeep_now = culture_upkeep_units();
  status["sc_culture_upkeep_per_day"] = culture_upkeep_now;
  status["sc_culture_upkeep_units"] = culture_upkeep_now;
  status["sc_culture_active"] = static_cast<std::int64_t>(culture_.active_count());
  status["sc_culture_venues"] = static_cast<std::int64_t>(culture_.venue_count());
  // M40-LABOR-01 / M47-MAIN-BALANCE: дневная раскладка труда, потребности и
  // покрытие стада. sc_labor_factor — доля покрытия труда (2 знака).
  std::int64_t herd_covered_now = 0;
  for (const Animal& animal : tamed_animals_.animals()) {
    if (animal.role == AnimalRole::Livestock && animal.covered &&
        (animal.kind == AnimalKind::Goat || animal.kind == AnimalKind::Chicken)) {
      ++herd_covered_now;
    }
  }
  const std::int64_t herd_feed_per_day_now =
      static_cast<std::int64_t>(tamed_animals_.herd_feed_units_per_day());
  status["sc_farmers"] = sc_farmers_;
  status["sc_herders"] = sc_herders_;
  status["sc_farmers_needed"] = sc_farmers_needed_;
  status["sc_herders_needed"] = sc_herders_needed_;
  status["sc_herd_covered"] = herd_covered_now;
  status["sc_herd_feed_per_day"] = herd_feed_per_day_now;
  status["sc_labor_factor"] =
      static_cast<double>(static_cast<std::int64_t>(sc_labor_factor_ * 100.0 + 0.5)) / 100.0;

  // --- M11-INT-06: население и последствия потребностей -------------------
  // M37-FIX-01: starving/dehydrated/exhausted считаются по живым: у мёртвого
  // флаги нужд заморожены на последнем тике, и без фильтра «starving=0» в
  // прогоне с ранними смертями был бы недостижим.
  std::int64_t starving = 0;
  std::int64_t dehydrated = 0;
  std::int64_t exhausted = 0;
  const std::size_t living_effects =
      std::min(resident_effects_.size(), std::min(residents_.size(), resident_vitals_.size()));
  for (std::size_t i = 0; i < living_effects; ++i) {
    if (resident_vitals_[i].dead) {
      continue;
    }
    const NeedEffects& effects = resident_effects_[i];
    if (effects.starving) {
      ++starving;
    }
    if (effects.dehydrated) {
      ++dehydrated;
    }
    if (effects.exhausted) {
      ++exhausted;
    }
  }
  // M37-FIX-01: население в статусе — живые (resident_vitals_ без dead), а не
  // размер residents_: мёртвые тела остаются в векторе до удаления.
  status["sc_population"] = living_count();
  status["sc_population_cap"] = static_cast<std::int64_t>(kPopulationCap);
  status["sc_migrants"] = sc_migrants_;
  status["sc_starving"] = starving;
  status["sc_dehydrated"] = dehydrated;
  status["sc_exhausted"] = exhausted;

  // --- M11-INT-07 / M47-MAIN-BALANCE: еда/вода и легенды -------------------
  const std::int64_t food_total_now = food_storage_.total();
  const std::int64_t living_now = living_count();
  const double spoil_per_day_now = food_storage_.spoil_per_day();
  const std::int64_t harvest_floor_now =
      static_cast<std::int64_t>(std::floor(std::max(0.0, harvest_ema_.value)));
  const std::int64_t animal_floor_now =
      static_cast<std::int64_t>(std::floor(std::max(0.0, animal_food_ema_.value)));
  status["sc_food"] = food_total_now;
  status["sc_food_fresh"] = food_storage_.fresh();
  status["sc_food_stored"] = food_storage_.stored();
  status["sc_water"] = sc_water_stock_;
  status["sc_fed"] = sc_fed_;
  status["sc_watered"] = sc_watered_;
  // M33-BAL-01: производство/потребление за сессию (в sidecar не входят).
  // M47-MAIN-BALANCE: переполнение не входит в produced; spoiled/wasted —
  // отдельные статьи баланса J (D-012).
  status["sc_food_produced"] = sc_food_produced_;
  status["sc_food_eaten"] = sc_food_eaten_;
  status["sc_food_spoiled"] = sc_food_spoiled_;
  status["sc_food_wasted"] = sc_food_wasted_;
  status["sc_food_external"] = sc_food_external_;
  status["sc_food_eaten_residents"] = sc_food_eaten_residents_;
  status["sc_herd_feed"] = sc_herd_feed_;
  status["sc_water_produced"] = sc_water_produced_;
  status["sc_water_wasted"] = sc_water_wasted_;
  status["sc_water_drunk"] = sc_water_drunk_;
  // M47-MAIN-BALANCE: EMA и гейт миграции (D-012). Значения совпадают с
  // формулами §2.1 ±1: sc_food_need = ceil(pop*1) + корм + содержание + ceil(порчи).
  status["sc_food_harvest_ema"] = harvest_ema_.value;
  status["sc_food_animal_ema"] = animal_food_ema_.value;
  status["sc_ema_samples"] = static_cast<std::int64_t>(harvest_ema_.samples);
  status["sc_food_prod_ema"] =
      static_cast<std::int64_t>(kFoodPerDayBase) + harvest_floor_now + animal_floor_now;
  status["sc_spoil_per_day"] = spoil_per_day_now;
  status["sc_food_need"] =
      food_need_units(living_now, herd_feed_per_day_now, culture_upkeep_now, spoil_per_day_now,
                      static_cast<double>(kFoodPerResidentPerDay));
  status["sc_water_need"] =
      water_need_units(living_now, static_cast<double>(kWaterPerResidentPerDay));
  status["sc_food_reserve"] = food_reserve_units(living_now, kMigrantFoodReservePerResident);
  status["sc_water_reserve"] = water_reserve_units(living_now, kMigrantWaterReservePerResident);
  status["sc_migration_gate"] = to_godot_string(sc_migration_gate_reason_);
  status["sc_migration_gate_reason"] = to_godot_string(sc_migration_gate_reason_);

  // --- M12-MAIN-01: DF-интерфейс (верхняя строка/лог) ---------------------
  // M37-FIX-01: верхняя строка тоже показывает живых — иначе счётчик
  // населения расходился бы со sc_population и целями.
  status["population"] = living_count();
  status["selected_x"] = static_cast<std::int64_t>(cursor_set_ ? cursor_x_ : -1);
  status["selected_y"] = static_cast<std::int64_t>(cursor_set_ ? cursor_y_ : -1);
  status["selected_z"] = static_cast<std::int64_t>(cursor_set_ ? cursor_z_ : -1);
  if (cursor_set_) {
    const godot::Dictionary info = get_tile_info(cursor_x_, cursor_y_, cursor_z_);
    status["tile_desc"] = info["desc"];
  } else {
    status["tile_desc"] = to_godot_string(std::string());
  }
  // Отчёт = события истории + легенды (герои/артефакты/осады).
  std::int64_t report_count = static_cast<std::int64_t>(history_.events.size());
  report_count += static_cast<std::int64_t>(legends_.figures.size());
  report_count += static_cast<std::int64_t>(legends_.artifacts.size());
  report_count += static_cast<std::int64_t>(legends_.sieges.size());
  status["report_count"] = report_count;
  std::int64_t idle_count = 0;
  if (work_) {
    for (std::size_t i = 0; i < worker_ids_.size() && i < residents_.size(); ++i) {
      if (i < resident_vitals_.size() && resident_vitals_[i].dead) {
        continue;
      }
      const work::WorkerState* state =
          worker_ids_[i] == kNoEntity ? nullptr : work_->worker(worker_ids_[i]);
      if (state == nullptr || state->job == 0) {
        ++idle_count;
      }
    }
  }
  status["idle_count"] = idle_count;
  // Сезон: 12 месяцев по 3 → 0..3 (зима/весна/лето/осень от месяца 1).
  status["season"] = static_cast<std::int64_t>((static_cast<std::int64_t>(clock_.month) - 1) / 3);

  // --- M13-INT-01: погода и события колонии -------------------------------
  const WeatherState& weather = weather_system_.state();
  status["weather"] = to_godot_string(weather_kind_name(weather.kind));
  // Абсолютная температура воздуха: комнатная + сезонный/погодный сдвиг.
  status["weather_temp_dk"] =
      static_cast<std::int64_t>(kRoomTemperatureDk + weather.temperature_offset_dk);
  status["weather_wind_x"] = static_cast<double>(weather.wind_x);
  status["weather_wind_y"] = static_cast<double>(weather.wind_y);
  status["weather_precip"] = static_cast<double>(weather.precipitation);

  // --- M47-MAIN-FIRE: огонь, дым, тепло, ожоги, молния --------------------
  status["sc_fire_burning"] = static_cast<std::int64_t>(fire_.active_tiles());
  status["sc_fire_damp"] = static_cast<std::int64_t>(fire_.damp_tiles());
  status["sc_fire_hot"] = static_cast<std::int64_t>(fire_.hot_tiles());
  status["sc_fire_ignitions"] = sc_fire_ignitions_;
  status["sc_fire_burned"] = sc_fire_burned_;
  status["sc_fire_collapses"] = sc_fire_collapses_;
  status["sc_fire_extinguished"] = sc_fire_extinguished_;
  status["sc_fire_burns"] = sc_fire_burns_;
  status["sc_fire_water_spent"] = sc_fire_water_spent_;
  status["sc_fire_dropped"] = static_cast<std::int64_t>(fire_.dropped_events());
  status["sc_fire_strikes"] = sc_fire_strikes_;
  status["sc_fire_wind_x"] = static_cast<double>(fire_.wind().x);
  status["sc_fire_wind_y"] = static_cast<double>(fire_.wind().y);
  status["sc_fire_hotspot_x"] = static_cast<std::int64_t>(fire_hotspot_x_);
  status["sc_fire_hotspot_y"] = static_cast<std::int64_t>(fire_hotspot_y_);
  status["sc_fire_hotspot_z"] = static_cast<std::int64_t>(fire_hotspot_z_);

  status["event_pending"] = event_pending_;
  if (event_pending_) {
    status["event_kind"] =
        to_godot_string(std::string(colony_events::event_kind_key(pending_event_.kind)));
    status["event_text"] = to_godot_string(event_text_for(pending_event_));
    status["event_people"] = static_cast<std::int64_t>(pending_event_.people);
    status["event_severity"] = static_cast<std::int64_t>(pending_event_.severity);
  } else {
    status["event_kind"] = to_godot_string(std::string());
    status["event_text"] = to_godot_string(std::string());
    status["event_people"] = static_cast<std::int64_t>(0);
    status["event_severity"] = static_cast<std::int64_t>(0);
  }
  godot::Array event_log_array;
  for (const std::string& note : event_log_) {
    event_log_array.push_back(to_godot_string(note));
  }
  status["event_log"] = event_log_array;

  status["legend_heroes"] = static_cast<std::int64_t>(legends_.figures.size());
  status["legend_artifacts"] = static_cast<std::int64_t>(legends_.artifacts.size());
  status["legend_sieges"] = static_cast<std::int64_t>(legends_.sieges.size());
  // Последние 5 записей среди героев/артефактов/осад по году, затем по виду:
  // формат строк — "figure: имя / fN (Y..Y)", "artifact: ...", "siege: ...".
  struct LegendLine {
    std::uint32_t year = 0;
    std::uint8_t kind = 0;
    std::string text;
  };
  std::vector<LegendLine> legend_lines;
  legend_lines.reserve(legends_.figures.size() + legends_.artifacts.size() +
                       legends_.sieges.size());
  for (const LegendaryFigure& figure : legends_.figures) {
    std::string text = "figure: " + figure.name + " / f" + std::to_string(figure.faction);
    text +=
        " (Y" + std::to_string(figure.birth_year) + ".." + std::to_string(figure.death_year) + ")";
    legend_lines.push_back(LegendLine{figure.death_year, 0, std::move(text)});
  }
  for (const Artifact& artifact : legends_.artifacts) {
    std::string text =
        "artifact: " + artifact.name + " / f" + std::to_string(artifact.owner_faction) + " (site " +
        std::to_string(artifact.origin_site) + ", Y" + std::to_string(artifact.year) + ")";
    legend_lines.push_back(LegendLine{artifact.year, 1, std::move(text)});
  }
  for (const Siege& siege : legends_.sieges) {
    std::string text = "siege: f" + std::to_string(siege.attacker) + " vs f" +
                       std::to_string(siege.defender) + " (site " + std::to_string(siege.site) +
                       ", Y" + std::to_string(siege.year) + ", " +
                       siege_outcome_name(siege.outcome) + ")";
    legend_lines.push_back(LegendLine{siege.year, 2, std::move(text)});
  }
  std::sort(legend_lines.begin(), legend_lines.end(), [](const LegendLine& a, const LegendLine& b) {
    if (a.year != b.year) {
      return a.year < b.year;
    }
    return a.kind < b.kind;
  });
  godot::Array recent_legends;
  const std::size_t legend_limit = 5;
  const std::size_t legend_first =
      legend_lines.size() > legend_limit ? legend_lines.size() - legend_limit : 0;
  for (std::size_t i = legend_first; i < legend_lines.size(); ++i) {
    recent_legends.push_back(to_godot_string(legend_lines[i].text));
  }
  status["legend_recent"] = recent_legends;

  status["sc_legend"] = to_godot_string(
      "S smelter A assembler R refinery M mill G gen B batt T turret | P pipe O tank | "
      "L lamp C crate = belt & smelt sink | D drill W pump | a deer b boar w wolf | "
      "g goat c chicken d/D dog | H shrine t tavern A art | "
      "? loot ! power X ai | V caravan r raider @ you | "
      "D dig Space pause +/- speed S/L save [ ] slice arrows pan");
  return status;
}

godot::Dictionary NeonDepths::get_dialogue() {
  const std::size_t count = residents_.size();
  if (count == 0) {
    return godot::Dictionary();
  }
  // Круговой обход от dialogue_index_: берём первого живого жителя. Мёртвые
  // (resident_vitals_[i].dead) не говорят, но остаются в residents_ до
  // update_deaths(), поэтому индекс пропускается, а не считается «нет живых».
  std::size_t index = count;
  for (std::size_t step = 0; step < count; ++step) {
    const std::size_t candidate = (dialogue_index_ + step) % count;
    if (candidate < resident_vitals_.size() && !resident_vitals_[candidate].dead) {
      index = candidate;
      break;
    }
  }
  if (index == count) {
    return godot::Dictionary(); // живых нет — реплики нет
  }

  const Resident& resident = residents_[index];
  DialogueInput input;
  input.speaker_name = "житель " + std::to_string(index);
  const bool wounded =
      index < resident_vitals_.size() &&
      has_open_wound(resident_vitals_[index].health, medical_system_.params().closed_wound_size_m);
  input.role = wounded ? "раненый" : "житель колонии";
  input.mood = resident.mood;
  if (raid_active_) {
    input.event = "рейд";
  } else if (need_value(resident.needs, NeedKind::Hunger) < kDialogueHungerThreshold) {
    input.event = "голод";
  } else {
    input.event = "обычный день";
  }
  input.created_tick = clock_.tick;

  // Чистая функция: без MlClient, без base_url, без сети. Тон выводится из
  // Mood, текст — детерминированный fallback-банк по тону и контексту.
  const DialogueLine line = dialogue_fallback(input, DialogueLanguage::Ru);

  godot::Dictionary reply;
  reply["name"] = to_godot_string(input.speaker_name);
  reply["text"] = to_godot_string(line.text);
  reply["tone"] = to_godot_string(std::string(dialogue_tone_name(line.tone)));
  reply["index"] = static_cast<std::int64_t>(index);
  dialogue_index_ = index + 1;
  return reply;
}

bool NeonDepths::save(godot::String path) {
  if (!demo_started_) {
    set_io_message("save: demo not started");
    return false;
  }
  const std::string path_utf8 = to_std_string(path);
  std::string error;
  const std::filesystem::path world_path(path_utf8);
  if (!save_world_file(world_path, world_, &error)) {
    set_io_message("save failed: " + (error.empty() ? path_utf8 : error));
    return false;
  }
  std::filesystem::path state_path = world_path;
  state_path += ".state";
  if (!save_demo_state(state_path)) {
    set_io_message("save: world ok, state failed");
    return false;
  }
  set_io_message("saved " + path_utf8);
  return true;
}

bool NeonDepths::load(godot::String path) {
  // Снимок полей, которые load_demo_state пишет до первой проверки: при
  // битом sidecar сцена пересобирается из сохранённых clock/seed, а не из
  // частично прочитанных «мусорных» значений.
  const Clock saved_clock = clock_;
  const std::uint64_t saved_seed = seed_;
  const std::int64_t saved_dig_count = dig_count_;
  const bool saved_raid_active = raid_active_;
  const std::string path_utf8 = to_std_string(path);
  std::string error;
  if (!load_world_file(std::filesystem::path(path_utf8), world_, &error)) {
    set_io_message("load failed: " + (error.empty() ? path_utf8 : error));
    return false;
  }
  // Тайлы в сейве уже в render-идентификаторах (их пишет save()), поэтому
  // normalize_tiles() здесь не вызывается.
  demo_started_ = true;
  params_ = SiteParams{};
  params_.size = world_.size;
  params_.seed = seed_;
  params_.surface_z = static_cast<std::int16_t>(
      std::clamp<int>(kDemoSurfaceZ, 0, std::max<int>(0, world_.size.z - 1)));

  camera_ = Camera{};
  camera_.center =
      Vec2f{static_cast<float>(world_.size.x) * 0.5f, static_cast<float>(world_.size.y) * 0.5f};
  camera_.z = site_surface_z(params_);
  camera_.zoom = 1.0f;

  power_system_.reset();
  mining_system_.reset();
  belts_.reset();
  std::filesystem::path state_path(path_utf8);
  state_path += ".state";
  // M32-SAVE-05: sidecar, который есть, но не разобрался, — это битый или
  // обрезанный файл, а не старый сейв без состояния. Такой load должен
  // вернуть false (а не «загрузить мир как раньше»); сцену при этом всё равно
  // собираем заново, чтобы не оставить полу-состояние.
  const bool state_present = std::filesystem::exists(state_path);
  if (!load_demo_state(state_path)) {
    // Sidecar отсутствует (старый сейв) или битый: восстанавливаем демо-сцену
    // как раньше, но результат загрузки сообщаем честно.
    props_.clear();
    raiders_.clear();
    reset_scene_counters();
    place_residents();
    // Формат sidecar не менялся: тела/раны/счётчики в него не входят и после
    // загрузки сбрасываются явно (история и караваны пересоздаются от seed).
    reset_extra_systems();
    // M11-INT-03: power/mining/belts тоже пересоздаются от загруженного мира.
    setup_industry();
    // M11-INT-05: животные в sidecar не входят — ставим их заново от seed.
    place_animals();
    // M32-INT-03: домашние животные и культура создаются заново (sidecar нет).
    setup_tamed_animals();
    setup_culture();
    if (state_present) {
      // Битый sidecar не должен оставлять часы/seed от частично прочитанных
      // полей: возвращаем снимок до разбора.
      clock_ = saved_clock;
      seed_ = saved_seed;
      dig_count_ = saved_dig_count;
      raid_active_ = saved_raid_active;
      params_.seed = seed_;
      set_io_message("load failed: corrupt state sidecar");
      return false;
    }
    // M47-MAIN-FIRE: дым из мира без sidecar рассеивать нечем (очередь
    // fading_smoke_ пуста), поэтому чистим сканом.
    clear_fire_smoke();
    set_io_message("loaded world (no state sidecar)");
    return true;
  }
  // M33-BAL-01: счётчики производства/потребления — статистика текущей сессии,
  // в sidecar их нет: после load считаем заново.
  sc_food_produced_ = 0;
  sc_food_eaten_ = 0;
  sc_food_spoiled_ = 0;
  sc_food_wasted_ = 0;
  sc_food_external_ = 0;
  sc_food_eaten_residents_ = 0;
  sc_herd_feed_ = 0;
  sc_herd_feed_per_day_ = 0;
  sc_herd_covered_ = 0;
  sc_water_produced_ = 0;
  sc_water_wasted_ = 0;
  sc_water_drunk_ = 0;
  // M47-MAIN-BALANCE: EMA не сохраняется; после load 3 суток миграция закрыта
  // прогревом, остаток порчи ведер сбрасывается reset_food_storage() ниже.
  harvest_ema_.reset();
  animal_food_ema_.reset();
  sc_migration_gate_reason_.clear();
  // M34-INT-01: продукция животных и дела Murder тоже сессионные: в v10 их нет,
  // после load счётчики начинаются с нуля (sc_murders_ дополнительно сбрасывает
  // reset_justice_systems() ниже). M34-INT-02: sc_animal_births_ пересчитает
  // apply_saved_fauna_culture() по id сохранённого приплода.
  sc_milk_ = 0;
  sc_eggs_ = 0;
  sc_animal_births_ = 0;
  sc_murders_ = 0;
  // M42-INT-01: выпас и содержание культуры тоже сессионные (в v13 их нет):
  // после load счётчики начинаются с нуля.
  sc_grazed_ = 0;
  sc_culture_upkeep_ = 0.0;
  sc_culture_upkeep_debt_ = 0;
  sc_culture_opened_ = 0;
  sc_culture_closed_ = 0;
  last_closed_venue_ = kNoVenue;
  culture_upkeep_due_ = false;
  // M40-LABOR-01: труд сессионный (в v13 его нет): доли полные до первой смены
  // суток, счётчики работников нулевые.
  sc_farmers_ = 0;
  sc_herders_ = 0;
  sc_farmers_needed_ = 0;
  sc_herders_needed_ = 0;
  sc_farm_factor_ = 1.0;
  sc_labor_factor_ = 1.0;
  // M38-TRADE-01: торговые счётчики тоже сессионные (в v13 их нет), а курсор
  // событий setup_trade() ниже ставит за стартовые Departed.
  sc_caravans_ = 0;
  sc_trade_food_ = 0;
  sc_trade_stone_ = 0;
  // M38-COMBAT-01: sc_raiders_killed_ тоже сессионный (в v13 нет). Здоровье
  // рейдеров load_demo_state() уже поставило параллельно загруженным raiders_.
  sc_raiders_killed_ = 0;
  last_day_farm_harvest_ = 0;
  last_day_animal_food_ = 0;
  next_hunger_log_tick_ = 0;
  // M47-LOOP-01: по умолчанию для старых v1–v13 — normal, обучение включено,
  // счётчики игрока с нуля; v14-блок ниже перезапишет значения.
  difficulty_index_ = kDifficultyNormalIndex;
  tutorial_enabled_ = true;
  reset_tutorial_state();
  reset_player_progress_counters();
  if (loaded_state_version_ >= kDemoStateVersionVitals) {
    // v2: здоровье/раны жителей и sc_* счётчики прочитаны из файла, поэтому
    // тела не трогаем. История и караваны у своих систем без публичного
    // serialize — пересоздаём детерминированно от seed (clock_ уже загружен),
    // а счётчик дней возвращаем сохранённый.
    generate_history();
    setup_trade();
    trade_days_ = loaded_trade_days_;
    // M11-INT-06: эффекты потребностей и счётчик мигрантов в v2 не входят —
    // сбрасываем их по числу загруженных жителей (эффекты пересчитает первый
    // тик, мигранты считаются как «население сверх стартовых 20»).
    resident_effects_.assign(residents_.size(), NeedEffects{});
    sc_migrants_ = residents_.size() > kResidentCount
                       ? static_cast<std::int64_t>(residents_.size() - kResidentCount)
                       : 0;
    // M13-INT-01: погода и генератор петиций в sidecar не входят — заново от seed.
    setup_weather();
    // M22-INT-01: семьи/отношения не сериализуются — граф и пары заново.
    setup_family();
    // M25-INT-01/M47-LOOP-01: сбрасываем цели; проверка — в конце load() после
    // восстановления ферм/семей/счётчиков (иначе увидели бы полу-состояние).
    setup_milestones();
  } else {
    // v1: новых полей в файле нет — сбрасываем их явно.
    reset_extra_systems();
  }
  // M47-MAIN-FIRE: огонь стартует заново после мира/погоды; дым из сейва
  // чистим сканом (очередь рассеивания транзиентна), затем восстанавливаем
  // активные ячейки v16 (v1–v15 — 0 горящих). setup_fire() вызывается и в
  // reset_extra_systems() для v1 — повторный вызов безопасен.
  setup_fire();
  clear_fire_smoke();
  apply_saved_fire();
  // M47-MAIN-BALANCE (D-017): склад еды. v15 несёт fresh/stored отдельными
  // i64; v3–v14 читаются как stored = старый sc_food, fresh = 0; v1–v2 —
  // стартовые запасы. Остаток порчи ведер сбрасывается (транзиентный).
  if (loaded_state_version_ >= kDemoStateVersionBalance && loaded_food_balance_valid_) {
    reset_food_storage(loaded_food_stored_, loaded_food_fresh_);
  } else {
    reset_food_storage(std::clamp<std::int64_t>(sc_food_stock_, 0, kFoodCap), 0);
  }
  setup_industry();
  // M32-INT-02: правосудие/лечение не сериализуются — сбрасываем перед
  // пересозданием воркеров, чтобы очередь не держала старые указатели.
  reset_justice_systems();
  // M26-SAVE-03: worker_ids_ после load должны соответствовать residents_ 1:1
  // (иначе индексы браков/детей из v6 и синхронизация позиций разъедутся).
  // setup_work() пересоздаёт доску/воркеров на загруженном населении.
  setup_work();
  // M34-SAVE-07: дела правосудия и сроки тюрьмы восстанавливаются после
  // worker_ids_ (индексы участников → сущности).
  if (loaded_state_version_ >= kDemoStateVersionJustice && loaded_justice_valid_ &&
      loaded_prison_valid_) {
    apply_saved_justice();
  }
  // M11-INT-05: состав фауны и позиции детерминированы от seed и мира, поэтому
  // sidecar формат не расширяем — животные пересоздаются после load.
  place_animals();
  // M32-INT-03: домашние животные и места культуры создаются детерминированно
  // от загруженного мира и resident[0]. M33-SAVE-06: для v10 их заменяют
  // записи файла (apply_saved_fauna_culture), для v1–v9 эти setup_* и есть
  // восстановление — в старом формате систем не было.
  setup_tamed_animals();
  setup_culture();
  if (loaded_state_version_ >= kDemoStateVersionFaunaCulture && loaded_fauna_valid_) {
    apply_saved_fauna_culture();
  }
  // M37-SAVE-09: кулдаун разведения из v13 применяется после восстановления
  // стада и до первого tick_day (иначе родители развелись бы повторно).
  // Id взят из v10-блока, поэтому find() находит животное; для v1–v12 блок
  // отсутствует (valid=false), кулдаун остаётся нулевым.
  if (loaded_state_version_ >= kDemoStateVersionAnimalCare && loaded_animal_care_valid_) {
    for (const SavedAnimalCare& care : loaded_animal_cooldowns_) {
      if (Animal* animal = tamed_animals_.find(static_cast<EntityId>(care.id))) {
        animal->breed_cooldown_days = care.breed_cooldown_days;
      }
    }
  }
  // M16-INT-01: склад из v4 восстанавливаем точно; для v1–v3 — стартовые 300/100.
  if (loaded_stock_valid_) {
    stockpile_.clear();
    stockpile_add(kStoneDefId, loaded_stock_stone_);
    stockpile_add(kWoodDefId, loaded_stock_wood_);
    construction_.set_store(&stockpile_);
    if (work_) {
      work_->set_construction(&construction_);
    }
  } else if (loaded_state_version_ < kDemoStateVersionStockpile) {
    setup_stockpile();
  }
  // M21-SAVE-02: pending-петиция, журнал и могилы из v5 применяются после
  // setup_weather() (она очищает петицию и журнал для нового мира).
  if (loaded_state_version_ >= kDemoStateVersionEvents) {
    if (loaded_pending_valid_) {
      pending_event_ = loaded_pending_event_;
      pending_event_key_ = loaded_pending_key_;
      pending_event_.text_key = pending_event_key_;
      event_pending_ = true;
    }
    event_log_ = loaded_event_log_;
    memorial_.clear();
    for (const Grave& grave : loaded_graves_) {
      (void)memorial_.add_grave(grave);
    }
    sc_graves_ = static_cast<std::int64_t>(memorial_.size());
  }
  // M28-INT-01: грядки из v7 (ключи x|y<<8|z<<16); для v1–v6 список пуст.
  farms_.clear();
  if (loaded_state_version_ >= kDemoStateVersionFarms && loaded_farms_valid_) {
    for (const std::uint32_t key : loaded_farms_) {
      const int fx = static_cast<int>(key & 0xFFu);
      const int fy = static_cast<int>((key >> 8u) & 0xFFu);
      const int fz = static_cast<int>((key >> 16u) & 0xFFu);
      if (fx < world_.size.x && fy < world_.size.y && fz < world_.size.z) {
        farms_.insert(key);
      }
    }
  }
  // M31-INT-01: культуры из v8; грядки, которых в v8 нет (файлы v1–v7 и
  // обрезанный по kDemoStateMaxFarms набор), пересаживаются на текущем тике —
  // иначе старая ферма после загрузки молча перестала бы расти.
  crops_.clear();
  if (loaded_crops_valid_) {
    for (const SavedCrop& saved : loaded_crops_) {
      if (farms_.count(saved.key) == 0) {
        continue; // запись о грядке, которой нет в восстановленном наборе
      }
      CropState crop;
      crop.growth = std::clamp(saved.growth, 0.0f, 1.0f);
      crop.mature = (saved.flags & 1u) != 0u;
      crop.dead = (saved.flags & 2u) != 0u;
      if (crop.dead) {
        crop.mature = false; // мёртвая грядка урожая не ждёт
      }
      crop.planted_tick = saved.planted_tick;
      crops_.emplace(saved.key, crop);
    }
  }
  {
    const auto plant_tick = static_cast<std::uint32_t>(clock_.tick != 0u ? clock_.tick : 1u);
    for (const std::uint32_t key : farms_) {
      if (crops_.count(key) != 0) {
        continue;
      }
      CropState crop;
      (void)plant_crop(crop, plant_tick);
      crops_.emplace(key, crop);
    }
  }
  // M26-SAVE-03: браки и дети из v6 — индексы в worker_ids_ == residents_.
  // M32-SAVE-05: v9 восстанавливает состояние пары (дни/тик/беременность) и
  // фокус/опыт/флаги детей через restore_marriage()/restore_child(); v6-only
  // файлы идут прежними add_marriage()/add_child(), как и раньше.
  const bool restore_family =
      loaded_state_version_ >= kDemoStateVersionFamily && loaded_family_valid_;
  const bool full_family_state = loaded_state_version_ >= kDemoStateVersionRelations;
  if (restore_family) {
    family_.clear();
    for (const SavedMarriage& marriage : loaded_marriages_) {
      if (marriage.a >= worker_ids_.size() || marriage.b >= worker_ids_.size()) {
        continue;
      }
      if (!full_family_state) {
        (void)family_.add_marriage(worker_ids_[marriage.a], worker_ids_[marriage.b], clock_.tick);
        continue;
      }
      Marriage restored;
      restored.a = worker_ids_[marriage.a];
      restored.b = worker_ids_[marriage.b];
      restored.married_tick = marriage.married_tick;
      restored.days_married = marriage.days_married;
      const bool expectant_valid =
          marriage.expectant != 0xFFFFFFFFu && marriage.expectant < worker_ids_.size();
      restored.expectant = expectant_valid ? worker_ids_[marriage.expectant] : kNoEntity;
      restored.pregnancy_days = expectant_valid ? marriage.pregnancy_days : 0u;
      (void)family_.restore_marriage(restored);
    }
    for (const SavedChild& child : loaded_children_) {
      if (child.child >= worker_ids_.size()) {
        continue;
      }
      const EntityId mother = child.mother == 0xFFFFFFFFu || child.mother >= worker_ids_.size()
                                  ? kNoEntity
                                  : worker_ids_[child.mother];
      const EntityId father = child.father == 0xFFFFFFFFu || child.father >= worker_ids_.size()
                                  ? kNoEntity
                                  : worker_ids_[child.father];
      if (!full_family_state) {
        (void)family_.add_child(worker_ids_[child.child], mother, father, child.age_days);
        continue;
      }
      Child restored;
      restored.id = worker_ids_[child.child];
      restored.mother = mother;
      restored.father = father;
      restored.age_days = child.age_days;
      restored.mother_dead = (child.flags & 1u) != 0u;
      restored.father_dead = (child.flags & 2u) != 0u;
      restored.focus = static_cast<Skill>(child.focus);
      // restore_child() не пересчитывает навыки: начисляем все 38 треков до
      // регистрации (порядок = skill_index). gain_xp насыщает опыт на пороге
      // уровня, поэтому восстановленное значение совпадает с сохранённым.
      for (std::size_t i = 0; i < kSkillCount; ++i) {
        if (child.xp[i] != 0) {
          (void)restored.skills.gain_xp(static_cast<Skill>(i + 1), child.xp[i]);
        }
      }
      (void)family_.restore_child(restored);
    }
    // Счётчик родов не сериализуется: после load считаем известных детей.
    sc_births_ = static_cast<std::int64_t>(family_.child_count());
  }
  // M32-SAVE-05: отношения восстанавливаются после setup_family() (она засевает
  // стартовые симпатии): для v9 — рёбра из файла, для v1–v8 граф пуст, потому
  // что в файле связей нет. Порядок рёбер не важен: граф — множество.
  relations_.clear();
  sc_relationship_memories_ = 0;
  if (loaded_state_version_ >= kDemoStateVersionRelations && loaded_relations_valid_) {
    for (const SavedRelation& edge : loaded_relations_) {
      if (edge.a >= worker_ids_.size() || edge.b >= worker_ids_.size()) {
        continue;
      }
      (void)relations_.add(worker_ids_[edge.a], worker_ids_[edge.b], edge.opinion, edge.flags);
    }
  }
  // M36-SAVE-08: память социальных событий из v12 применяется последней, когда
  // worker_ids_ готовы (setup_work) и рёбра уже восстановлены. record_memory
  // зажимает вес в 1..100 и обновляет запись о том же участнике, поэтому
  // несколько воспоминаний об одном жителе безопасны. Для v1–v11 valid=false:
  // блока нет, граф остаётся без памяти.
  if (loaded_state_version_ >= kDemoStateVersionMemories && loaded_memories_valid_) {
    for (const SavedMemory& memory : loaded_memories_) {
      if (memory.a >= worker_ids_.size() || memory.b >= worker_ids_.size()) {
        continue;
      }
      const EntityId a = worker_ids_[memory.a];
      const EntityId b = worker_ids_[memory.b];
      if (a == kNoEntity || b == kNoEntity || a == b) {
        continue;
      }
      (void)relations_.record_memory(a, b, static_cast<SocialEvent>(memory.event), memory.tick,
                                     static_cast<int>(memory.weight));
    }
  }
  sc_relationship_memories_ = static_cast<std::int64_t>(relations_.memory_entries());
  // M47-LOOP-01: восстановление блока v14 (цели/обучение/сложность/счётчики)
  // и немедленная перепроверка целей/обучения после load (§7.3, §7.9).
  if (loaded_state_version_ >= kDemoStateVersionM47 && loaded_m47_valid_) {
    difficulty_index_ = loaded_m47_difficulty_;
    tutorial_enabled_ = loaded_m47_tutorial_enabled_;
    goal_done_ = loaded_m47_goal_done_;
    tutorial_done_ = loaded_m47_tutorial_done_;
    sc_player_digs_ = loaded_m47_player_digs_;
    sc_player_builds_ = loaded_m47_player_builds_;
    sc_built_tiles_ = loaded_m47_built_tiles_;
    sc_completed_jobs_ = loaded_m47_completed_jobs_;
    sc_raid_survived_ = loaded_m47_raid_survived_;
    // M47-LOOP-01 (ревью): сохранённый tutorial_step используется как есть;
    // load_demo_state отверг несогласованные enabled/mask/step (D-017).
    tutorial_step_ = loaded_m47_tutorial_step_;
    if (!tutorial_enabled_) {
      tutorial_done_.fill(false);
      tutorial_step_ = -1;
      tutorial_done_count_ = 0;
    } else {
      std::int64_t done_count = 0;
      for (std::size_t i = 0; i < kTutorialStepCount; ++i) {
        if (tutorial_done_[i]) {
          ++done_count;
        }
      }
      tutorial_done_count_ = done_count;
    }
    raid_survived_credited_ = false;
  } else {
    difficulty_index_ = kDifficultyNormalIndex;
    tutorial_enabled_ = true;
  }
  // M47-MAIN-BALANCE: покрытие стада и труд после восстановления животных и
  // грядок; animal_factor/covered из файла не читаются — coverage()
  // выставляется здесь, иначе скот с дефолтным covered=true пасся бы без
  // пастухов (D-013). load не меняет суммарный склад и не платит культуру.
  update_labor();
  // M47-LOOP-01 (ревью): v14/v15 уже несут цель/шаг/маску в файле — не
  // «догоняем» прогресс после load (иначе save между 20-тиковыми проверками
  // менял бы goal_done/tutorial_step). Старые v1–v13 пересчитываются сразу.
  if (loaded_state_version_ >= kDemoStateVersionM47 && loaded_m47_valid_) {
    refresh_progress_arrays();
  } else {
    evaluate_milestones();
  }
  set_io_message("loaded " + path_utf8);
  return true;
}

bool NeonDepths::save_demo_state(const std::filesystem::path& path) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) {
    return false;
  }
  const auto put = [&out](const void* data, std::size_t size) {
    out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
  };
  char magic[8] = {'N', 'D', 'D', 'E', 'M', 'O', '0', '1'};
  put(magic, sizeof(magic));
  // Версия 16 (D-011/D-017): блоки v2–v15 остаются на своих местах байт-в-байт,
  // v16 дописывает в конец активные ячейки огня. Старые версии читаются
  // ветками загрузчика; damp/hot_/tile_fuel_/fading_smoke_ транзиентны.
  std::uint32_t version = kDemoStateVersionFire;
  put(&version, sizeof(version));
  put(&clock_.tick, sizeof(clock_.tick));
  put(&clock_.tick_in_day, sizeof(clock_.tick_in_day));
  put(&clock_.day, sizeof(clock_.day));
  put(&clock_.month, sizeof(clock_.month));
  put(&clock_.year, sizeof(clock_.year));
  put(&seed_, sizeof(seed_));
  const std::int16_t surface = params_.surface_z;
  put(&surface, sizeof(surface));
  put(&dig_count_, sizeof(dig_count_));
  std::uint8_t raid = raid_active_ ? 1 : 0;
  put(&raid, sizeof(raid));

  const auto put_residents = [&put](const std::vector<Resident>& list) {
    std::uint32_t count = static_cast<std::uint32_t>(list.size());
    put(&count, sizeof(count));
    for (const Resident& resident : list) {
      put(&resident.pos, sizeof(resident.pos));
      put(&resident.needs, sizeof(resident.needs));
      put(&resident.mood, sizeof(resident.mood));
    }
  };
  put_residents(residents_);
  put_residents(raiders_);

  std::uint32_t prop_count = static_cast<std::uint32_t>(props_.size());
  put(&prop_count, sizeof(prop_count));
  for (const DemoProp& prop : props_) {
    put(&prop.pos, sizeof(prop.pos));
    put(&prop.glyph, sizeof(prop.glyph));
    std::uint8_t fg = static_cast<std::uint8_t>(prop.fg);
    put(&fg, sizeof(fg));
    std::uint16_t label_size = static_cast<std::uint16_t>(prop.label.size());
    put(&label_size, sizeof(label_size));
    put(prop.label.data(), label_size);
  }
  const std::int32_t counters[7] = {sc_ore_,   sc_water_,    sc_ruins_, sc_loot_,
                                    sc_power_, sc_machines_, sc_belts_};
  put(counters, sizeof(counters));

  // --- v2: здоровье/раны жителей ------------------------------------------
  // Body восстанавливается из того же показательного плана (showcase_body_plan),
  // поэтому сохраняем только изменяемое: целостность слоёв тканей. Health
  // пишется по полям, Wound/Condition — сырыми байтами: оба trivially copyable,
  // а sizeof(Wound) закреплён контрактом как часть формата сейва.
  const auto vitals_count = static_cast<std::uint32_t>(resident_vitals_.size());
  put(&vitals_count, sizeof(vitals_count));
  for (const ResidentVitals& vitals : resident_vitals_) {
    const std::uint8_t dead = vitals.dead ? 1u : 0u;
    put(&dead, sizeof(dead));
    put(&vitals.death_tick, sizeof(vitals.death_tick));
    const Health& health = vitals.health;
    put(&health.blood, sizeof(health.blood));
    put(&health.pain, sizeof(health.pain));
    put(&health.shock, sizeof(health.shock));
    put(&health.consciousness, sizeof(health.consciousness));
    put(&health.oxygen, sizeof(health.oxygen));
    put(&health.temperature_dk, sizeof(health.temperature_dk));
    put(&health.dizziness, sizeof(health.dizziness));
    put(&health.nausea, sizeof(health.nausea));
    put(&health.grime, sizeof(health.grime));
    const auto wound_count = static_cast<std::uint32_t>(health.wounds.size());
    put(&wound_count, sizeof(wound_count));
    for (const Wound& wound : health.wounds) {
      put(&wound, sizeof(wound));
    }
    const auto condition_count = static_cast<std::uint32_t>(health.conditions.size());
    put(&condition_count, sizeof(condition_count));
    for (const Condition& condition : health.conditions) {
      put(&condition, sizeof(condition));
    }
    const auto part_count = static_cast<std::uint32_t>(vitals.body.parts.size());
    put(&part_count, sizeof(part_count));
    for (const BodyPart& part : vitals.body.parts) {
      put(&part.tissue_count, sizeof(part.tissue_count));
      for (std::size_t layer = 0; layer < part.tissue_count && layer < kMaxTissueLayers; ++layer) {
        const float integrity = part.tissues[layer].integrity;
        put(&integrity, sizeof(integrity));
      }
    }
  }

  // --- v2: счётчики витрины M11-INT-01/04 ---------------------------------
  put(&sc_deaths_, sizeof(sc_deaths_));
  put(&sc_treated_, sizeof(sc_treated_));
  put(&sc_stock_ore_, sizeof(sc_stock_ore_));
  put(&sc_stock_bars_, sizeof(sc_stock_bars_));
  put(&sc_bars_smelted_, sizeof(sc_bars_smelted_));
  put(&sc_smelt_waste_, sizeof(sc_smelt_waste_));
  put(&sc_smelters_, sizeof(sc_smelters_));
  put(&trade_days_, sizeof(trade_days_));

  // --- v3: запасы еды/воды и счётчики кормления ----------------------------
  put(&sc_food_stock_, sizeof(sc_food_stock_));
  put(&sc_water_stock_, sizeof(sc_water_stock_));
  put(&sc_fed_, sizeof(sc_fed_));
  put(&sc_watered_, sizeof(sc_watered_));

  // --- v4: содержимое склада (камень/дерево) ------------------------------
  std::uint32_t stone = stockpile_.count_of(kStoneDefId);
  std::uint32_t wood = stockpile_.count_of(kWoodDefId);
  put(&stone, sizeof(stone));
  put(&wood, sizeof(wood));

  // --- v5: петиция, журнал событий и могилы --------------------------------
  const auto put_string = [&put](const std::string& text) {
    std::uint16_t size = static_cast<std::uint16_t>(
        std::min<std::size_t>(text.size(), static_cast<std::size_t>(kDemoStateMaxString)));
    put(&size, sizeof(size));
    if (size != 0) {
      put(text.data(), size);
    }
  };
  const std::uint8_t pending = event_pending_ ? 1u : 0u;
  put(&pending, sizeof(pending));
  if (event_pending_) {
    const std::uint16_t kind = static_cast<std::uint16_t>(pending_event_.kind);
    put(&kind, sizeof(kind));
    put(&pending_event_.day, sizeof(pending_event_.day));
    put(&pending_event_.faction, sizeof(pending_event_.faction));
    put(&pending_event_.people, sizeof(pending_event_.people));
    const std::uint8_t severity = pending_event_.severity;
    put(&severity, sizeof(severity));
    // Причина (text_key) — строкой, чтобы после load восстановить текст.
    put_string(std::string(pending_event_.text_key));
  }
  const auto log_count = static_cast<std::uint32_t>(event_log_.size());
  put(&log_count, sizeof(log_count));
  for (const std::string& note : event_log_) {
    put_string(note);
  }
  const auto grave_count = static_cast<std::uint32_t>(memorial_.size());
  put(&grave_count, sizeof(grave_count));
  for (const Grave& grave : memorial_.graves()) {
    put_string(grave.name);
    put(&grave.year, sizeof(grave.year));
    const std::uint16_t cause = static_cast<std::uint16_t>(grave.cause);
    put(&cause, sizeof(cause));
    put(&grave.site, sizeof(grave.site));
  }

  // --- v6: браки и дети ----------------------------------------------------
  // Пишем индексы в residents_/worker_ids_ (они выровнены 1:1), а не raw
  // EntityId: после load сущности создаются заново. Браки/дети, чьих
  // участников нет в worker_ids_, пропускаем — счётчик считаем по факту.
  const auto index_of = [this](EntityId id) -> std::uint32_t {
    for (std::size_t i = 0; i < worker_ids_.size(); ++i) {
      if (worker_ids_[i] == id) {
        return static_cast<std::uint32_t>(i);
      }
    }
    return 0xFFFFFFFFu;
  };
  std::vector<SavedMarriage> marriages;
  marriages.reserve(family_.married_count());
  for (const Marriage& marriage : family_.marriages()) {
    const std::uint32_t a = index_of(marriage.a);
    const std::uint32_t b = index_of(marriage.b);
    if (a == 0xFFFFFFFFu || b == 0xFFFFFFFFu) {
      continue;
    }
    SavedMarriage saved;
    saved.a = a;
    saved.b = b;
    // M32-SAVE-05: состояние брака пишется отдельным блоком v9 в этом же
    // порядке; носитель беременности, которого нет среди жителей, не пишем,
    // иначе блок v9 стал бы несогласованным (беременность без носителя).
    saved.days_married = marriage.days_married;
    saved.married_tick = marriage.married_tick;
    const std::uint32_t expectant =
        marriage.expectant == kNoEntity ? 0xFFFFFFFFu : index_of(marriage.expectant);
    saved.expectant = expectant;
    saved.pregnancy_days = expectant == 0xFFFFFFFFu ? 0u : marriage.pregnancy_days;
    marriages.push_back(saved);
  }
  const auto marriage_count = static_cast<std::uint32_t>(marriages.size());
  put(&marriage_count, sizeof(marriage_count));
  for (const SavedMarriage& marriage : marriages) {
    put(&marriage.a, sizeof(marriage.a));
    put(&marriage.b, sizeof(marriage.b));
  }

  std::vector<SavedChild> children;
  children.reserve(family_.child_count());
  for (const Child& child : family_.children()) {
    const std::uint32_t index = index_of(child.id);
    if (index == 0xFFFFFFFFu) {
      continue;
    }
    SavedChild saved;
    saved.child = index;
    saved.mother = child.mother == kNoEntity ? 0xFFFFFFFFu : index_of(child.mother);
    saved.father = child.father == kNoEntity ? 0xFFFFFFFFu : index_of(child.father);
    saved.age_days = child.age_days;
    // M32-SAVE-05: фокусный навык (id 1..38), флаги смерти родителей (1
    // mother_dead, 2 father_dead) и все 38 треков опыта в порядке skill_index —
    // отдельным блоком v9. Опыт фокуса не отдельно: он часть массива.
    saved.focus = static_cast<std::uint8_t>(child.focus);
    saved.flags =
        static_cast<std::uint8_t>((child.mother_dead ? 1u : 0u) | (child.father_dead ? 2u : 0u));
    for (std::size_t i = 0; i < kSkillCount; ++i) {
      saved.xp[i] = child.skills.xp(static_cast<Skill>(i + 1));
    }
    children.push_back(saved);
  }
  const auto child_count = static_cast<std::uint32_t>(children.size());
  put(&child_count, sizeof(child_count));
  for (const SavedChild& child : children) {
    put(&child.child, sizeof(child.child));
    put(&child.mother, sizeof(child.mother));
    put(&child.father, sizeof(child.father));
    put(&child.age_days, sizeof(child.age_days));
  }

  // --- v7: ключи грядок ----------------------------------------------------
  // Порядок unordered_set не определён, поэтому ключи сортируются: save должен
  // быть байт-детерминированным для одинакового состояния. Пишем не больше
  // kDemoStateMaxFarms ключей (излишек при следующем save обрежется — витрина
  // держит грядки в разумных пределах).
  std::vector<std::uint32_t> farm_keys(farms_.begin(), farms_.end());
  std::sort(farm_keys.begin(), farm_keys.end());
  const std::uint32_t farm_count =
      std::min<std::uint32_t>(static_cast<std::uint32_t>(farm_keys.size()), kDemoStateMaxFarms);
  put(&farm_count, sizeof(farm_count));
  for (std::uint32_t i = 0; i < farm_count; ++i) {
    put(&farm_keys[i], sizeof(farm_keys[i]));
  }

  // --- v8: состояние грядок ------------------------------------------------
  // Порядок unordered_map не определён: записи сортируются по ключу тайла,
  // поэтому файл байт-детерминирован. Порядок полей зафиксирован: u32 key,
  // u8 flags (1 mature, 2 dead), u32 planted_tick, float growth. Ключи те же,
  // что в v7 (блок v7 остаётся, чтобы старые загрузчики видели набор грядок),
  // поэтому при load v8 набор сверяется с farms_, а недостающие грядки
  // досаживаются.
  std::vector<std::pair<std::uint32_t, const CropState*>> crop_rows;
  crop_rows.reserve(crops_.size());
  for (const auto& entry : crops_) {
    crop_rows.emplace_back(entry.first, &entry.second);
  }
  std::sort(crop_rows.begin(), crop_rows.end(),
            [](const auto& lhs, const auto& rhs) { return lhs.first < rhs.first; });
  const std::uint32_t crop_count =
      std::min<std::uint32_t>(static_cast<std::uint32_t>(crop_rows.size()), kDemoStateMaxFarms);
  put(&crop_count, sizeof(crop_count));
  for (std::uint32_t i = 0; i < crop_count; ++i) {
    const std::uint32_t key = crop_rows[i].first;
    const CropState& crop = *crop_rows[i].second;
    put(&key, sizeof(key));
    const std::uint8_t flags =
        static_cast<std::uint8_t>((crop.mature ? 1u : 0u) | (crop.dead ? 2u : 0u));
    put(&flags, sizeof(flags));
    put(&crop.planted_tick, sizeof(crop.planted_tick));
    put(&crop.growth, sizeof(crop.growth));
  }

  // --- v9: отношения, состояние браков и навыки детей ----------------------
  // Рёбра идут в порядке residents_: для каждого жителя — top() по убыванию
  // |opinion| (порядок детерминирован и не зависит от хеш-таблицы графа).
  // Пишем ВСЕ рёбра, включая нулевые: иначе edge_count после load падал бы
  // (272 -> 23), хотя нулевое ребро — часть структуры графа и снова оживёт
  // при следующем социальном событии. Индексы — позиции в residents_/
  // worker_ids_ (как у браков);
  // излишек сверх kDemoStateMaxRelations обрезается на следующем save.
  std::vector<Relationship> edges;
  edges.reserve(RelationshipGraph::kMaxEdgesPerEntity);
  std::vector<SavedRelation> relation_edges;
  relation_edges.reserve(std::min<std::size_t>(relations_.edge_count(), kDemoStateMaxRelations));
  for (std::size_t i = 0; i < worker_ids_.size() && relation_edges.size() < kDemoStateMaxRelations;
       ++i) {
    const EntityId from = worker_ids_[i];
    if (from == kNoEntity) {
      continue;
    }
    relations_.top(from, RelationshipGraph::kMaxEdgesPerEntity, edges);
    for (const Relationship& edge : edges) {
      const std::uint32_t to = index_of(edge.other);
      if (to == 0xFFFFFFFFu) {
        continue; // связь на сущность вне residents_ (витрина таких не держит)
      }
      SavedRelation saved;
      saved.a = static_cast<std::uint32_t>(i);
      saved.b = to;
      saved.opinion = edge.opinion;
      saved.flags = edge.flags;
      relation_edges.push_back(saved);
      if (relation_edges.size() >= kDemoStateMaxRelations) {
        break;
      }
    }
  }
  // Перебор residents_ уже упорядочен, но top() сортирует рёбра по opinion —
  // фиксируем порядок записи явно: (a_index, b_index). Только порядок, формат
  // не меняется.
  std::sort(relation_edges.begin(), relation_edges.end(),
            [](const SavedRelation& lhs, const SavedRelation& rhs) {
              if (lhs.a != rhs.a) {
                return lhs.a < rhs.a;
              }
              return lhs.b < rhs.b;
            });
  const auto relation_count = static_cast<std::uint32_t>(relation_edges.size());
  put(&relation_count, sizeof(relation_count));
  for (const SavedRelation& edge : relation_edges) {
    put(&edge.a, sizeof(edge.a));
    put(&edge.b, sizeof(edge.b));
    put(&edge.opinion, sizeof(edge.opinion));
    put(&edge.flags, sizeof(edge.flags));
  }

  // Браки: те же записи и тот же порядок, что в v6-блоке (a,b), плюс состояние
  // пары: дни супружества, тик заключения, носитель беременности (индекс или
  // 0xFFFFFFFF) и её дни.
  put(&marriage_count, sizeof(marriage_count));
  for (const SavedMarriage& marriage : marriages) {
    put(&marriage.days_married, sizeof(marriage.days_married));
    put(&marriage.married_tick, sizeof(marriage.married_tick));
    put(&marriage.expectant, sizeof(marriage.expectant));
    put(&marriage.pregnancy_days, sizeof(marriage.pregnancy_days));
  }

  // Дети: те же записи, что в v6-блоке, плюс фокус (id 1..38), флаги смерти
  // родителей (1 mother_dead, 2 father_dead) и все 38 треков опыта в порядке
  // skill_index.
  put(&child_count, sizeof(child_count));
  for (const SavedChild& child : children) {
    put(&child.focus, sizeof(child.focus));
    put(&child.flags, sizeof(child.flags));
    for (std::size_t i = 0; i < kSkillCount; ++i) {
      put(&child.xp[i], sizeof(child.xp[i]));
    }
  }

  // --- v10: домашние животные и места культуры -----------------------------
  // Записи сортируются (животные по сырому id, места по (kind, pos)): порядок
  // вектора систем зависит от истории мутаций, а файл должен быть байт-
  // детерминирован. Формат животного: u32 id, u8 kind, u8 role, f32 health01,
  // f32 hunger01, f32 tameness01, u8 flags (1 tame | 2 guarding), Vec3i pos.
  // Формат места: u8 kind, f32 quality01, f32 upkeep, u8 active, Vec3i pos.
  // Излишек сверх kDemoStateMaxFauna/kDemoStateMaxVenues обрезается.
  std::vector<const Animal*> animal_rows;
  animal_rows.reserve(tamed_animals_.size());
  for (const Animal& animal : tamed_animals_.animals()) {
    animal_rows.push_back(&animal);
  }
  std::sort(animal_rows.begin(), animal_rows.end(), [](const Animal* lhs, const Animal* rhs) {
    return animal_raw_id(lhs->id) < animal_raw_id(rhs->id);
  });
  const std::uint32_t animal_rows_count =
      std::min<std::uint32_t>(static_cast<std::uint32_t>(animal_rows.size()), kDemoStateMaxFauna);
  put(&animal_rows_count, sizeof(animal_rows_count));
  for (std::uint32_t i = 0; i < animal_rows_count; ++i) {
    const Animal& animal = *animal_rows[i];
    const std::uint32_t raw_id = animal_raw_id(animal.id);
    const std::uint8_t kind = static_cast<std::uint8_t>(animal.kind);
    const std::uint8_t role = static_cast<std::uint8_t>(animal.role);
    const std::uint8_t flags =
        static_cast<std::uint8_t>((animal.tame ? 1u : 0u) | (animal.guarding ? 2u : 0u));
    put(&raw_id, sizeof(raw_id));
    put(&kind, sizeof(kind));
    put(&role, sizeof(role));
    put(&animal.health01, sizeof(animal.health01));
    put(&animal.hunger01, sizeof(animal.hunger01));
    put(&animal.tameness01, sizeof(animal.tameness01));
    put(&flags, sizeof(flags));
    put(&animal.pos, sizeof(animal.pos));
  }

  std::vector<const Venue*> venue_rows;
  venue_rows.reserve(culture_.venue_count());
  for (const Venue& venue : culture_.venues()) {
    venue_rows.push_back(&venue);
  }
  std::sort(venue_rows.begin(), venue_rows.end(), [](const Venue* lhs, const Venue* rhs) {
    if (lhs->kind != rhs->kind) {
      return static_cast<std::uint8_t>(lhs->kind) < static_cast<std::uint8_t>(rhs->kind);
    }
    if (lhs->pos.x != rhs->pos.x) {
      return lhs->pos.x < rhs->pos.x;
    }
    if (lhs->pos.y != rhs->pos.y) {
      return lhs->pos.y < rhs->pos.y;
    }
    return lhs->pos.z < rhs->pos.z;
  });
  const std::uint32_t venue_rows_count =
      std::min<std::uint32_t>(static_cast<std::uint32_t>(venue_rows.size()), kDemoStateMaxVenues);
  put(&venue_rows_count, sizeof(venue_rows_count));
  for (std::uint32_t i = 0; i < venue_rows_count; ++i) {
    const Venue& venue = *venue_rows[i];
    const std::uint8_t kind = static_cast<std::uint8_t>(venue.kind);
    const std::uint8_t active = venue.active ? 1u : 0u;
    put(&kind, sizeof(kind));
    put(&venue.quality01, sizeof(venue.quality01));
    put(&venue.upkeep, sizeof(venue.upkeep));
    put(&active, sizeof(active));
    put(&venue.pos, sizeof(venue.pos));
  }

  // --- v11: дела правосудия и сроки тюрьмы --------------------------------
  // Дела идут в порядке регистрации — он детерминирован. Пишутся только
  // разобранные (judged) дела: формат хранит вердикт, а дело без приговора
  // после load пришлось бы либо выдумывать, либо терять; к моменту save
  // трибунал уже разобрал все дела прошлых суток. Если разобранных дел больше
  // kDemoStateMaxJusticeCases, сохраняются последние: свежая история важнее, а
  // last_judged_ после load равен case_count(), поэтому приговоры не
  // переигрываются. Участники — индексы residents_/worker_ids_ (-1 — нет
  // среди жителей: внешний нападавший, умерший/изгнанный). Свидетели, которых
  // больше нет среди жителей, пропускаются. Формат: u8 type, u8 verdict,
  // f32 damage, Tick tick, i32 accused, i32 victim, u8 witness_count +
  // индексы, u8 evidence_count + u32 DefId.
  const auto case_index = [&index_of](EntityId id) -> std::int32_t {
    const std::uint32_t index = index_of(id);
    return index == 0xFFFFFFFFu ? kSavedNoResident : static_cast<std::int32_t>(index);
  };
  const std::uint32_t total_cases = static_cast<std::uint32_t>(justice_.case_count());
  std::vector<std::uint32_t> judged_cases;
  judged_cases.reserve(std::min<std::size_t>(total_cases, kDemoStateMaxJusticeCases));
  for (std::uint32_t case_id = 0; case_id < total_cases; ++case_id) {
    const CaseResult* result = justice_.result(case_id);
    if (result == nullptr || !result->judged) {
      continue;
    }
    judged_cases.push_back(case_id);
  }
  const std::uint32_t first_case =
      judged_cases.size() > kDemoStateMaxJusticeCases
          ? static_cast<std::uint32_t>(judged_cases.size() - kDemoStateMaxJusticeCases)
          : 0u;
  const std::uint32_t saved_case_count =
      static_cast<std::uint32_t>(judged_cases.size()) - first_case;
  put(&saved_case_count, sizeof(saved_case_count));
  for (std::uint32_t i = first_case; i < judged_cases.size(); ++i) {
    const std::uint32_t case_id = judged_cases[i];
    const CrimeRecord* crime = justice_.crime(case_id);
    const CaseResult* result = justice_.result(case_id);
    if (crime == nullptr || result == nullptr) {
      continue; // не достижимо: judged_cases собраны из того же состояния
    }
    const std::uint8_t type = static_cast<std::uint8_t>(crime->type);
    const std::uint8_t verdict = static_cast<std::uint8_t>(result->verdict);
    const std::int32_t accused = case_index(crime->accused);
    const std::int32_t victim = case_index(crime->victim);
    std::vector<std::int32_t> witnesses;
    witnesses.reserve(crime->witnesses.size());
    for (const EntityId witness : crime->witnesses) {
      const std::uint32_t index = index_of(witness);
      if (index != 0xFFFFFFFFu) {
        witnesses.push_back(static_cast<std::int32_t>(index));
      }
    }
    const std::uint8_t witness_count = static_cast<std::uint8_t>(witnesses.size());
    const std::uint8_t evidence_count = static_cast<std::uint8_t>(crime->evidence.size());
    put(&type, sizeof(type));
    put(&verdict, sizeof(verdict));
    put(&crime->damage, sizeof(crime->damage));
    put(&crime->tick, sizeof(crime->tick));
    put(&accused, sizeof(accused));
    put(&victim, sizeof(victim));
    put(&witness_count, sizeof(witness_count));
    for (const std::int32_t index : witnesses) {
      put(&index, sizeof(index));
    }
    put(&evidence_count, sizeof(evidence_count));
    for (const DefId evidence : crime->evidence) {
      put(&evidence, sizeof(evidence));
    }
  }

  // Срок тюрьмы пишется по жителю (0 — не сидит). Размер обязан совпасть с
  // населением: после load это проверяется, иначе sidecar отвергается.
  // Изгнанные не пишутся: они удалены из residents_, а exiled_ после load
  // ложные.
  const std::uint32_t prison_count = static_cast<std::uint32_t>(residents_.size());
  put(&prison_count, sizeof(prison_count));
  for (std::size_t i = 0; i < residents_.size(); ++i) {
    const Tick until = i < prison_until_.size() ? prison_until_[i] : 0;
    put(&until, sizeof(until));
  }

  // --- v12: память социальных событий --------------------------------------
  // Перебираем worker_ids_ (индексы residents_ 1:1) и для каждого жителя берём
  // relations_.memories(id)/memory_count(id). Пишем только воспоминания о
  // других жителях (index_of != -1) с весом 1..100 (0 — «забыто» и не
  // хранится), событие < SocialEvent::Count. Записи сортируются по (a, b):
  // порядок вытеснения/обновления в графе не влияет на байты файла. Излишек
  // сверх kDemoStateMaxRelationMemories обрезается (у жителя <= 8 записей).
  std::vector<SavedMemory> memories;
  memories.reserve(
      std::min<std::size_t>(relations_.memory_entries(), kDemoStateMaxRelationMemories));
  for (std::size_t i = 0; i < worker_ids_.size() && memories.size() < kDemoStateMaxRelationMemories;
       ++i) {
    const EntityId from = worker_ids_[i];
    if (from == kNoEntity) {
      continue;
    }
    const std::size_t memory_count = relations_.memory_count(from);
    const RelationMemory* entries = relations_.memories(from);
    if (entries == nullptr) {
      continue;
    }
    for (std::size_t m = 0; m < memory_count && memories.size() < kDemoStateMaxRelationMemories;
         ++m) {
      const RelationMemory& memory = entries[m];
      const std::uint32_t to = index_of(memory.other);
      if (to == 0xFFFFFFFFu || to == static_cast<std::uint32_t>(i)) {
        continue; // память о сущности вне жителей или о себе граф не держит
      }
      if (memory.weight < 1 || memory.weight > kMaxMemoryWeight) {
        continue; // weight 0 — «забыто», вне 1..100 — не пишем
      }
      const std::uint8_t event = static_cast<std::uint8_t>(memory.event);
      if (event >= static_cast<std::uint8_t>(SocialEvent::Count)) {
        continue; // неизвестное событие
      }
      SavedMemory saved;
      saved.a = static_cast<std::uint32_t>(i);
      saved.b = to;
      saved.weight = memory.weight;
      saved.tick = memory.tick;
      saved.event = event;
      memories.push_back(saved);
    }
  }
  std::sort(memories.begin(), memories.end(), [](const SavedMemory& lhs, const SavedMemory& rhs) {
    if (lhs.a != rhs.a) {
      return lhs.a < rhs.a;
    }
    return lhs.b < rhs.b;
  });
  const std::uint32_t memory_count_out = static_cast<std::uint32_t>(memories.size());
  put(&memory_count_out, sizeof(memory_count_out));
  for (const SavedMemory& memory : memories) {
    put(&memory.a, sizeof(memory.a));
    put(&memory.b, sizeof(memory.b));
    put(&memory.weight, sizeof(memory.weight));
    put(&memory.tick, sizeof(memory.tick));
    put(&memory.event, sizeof(memory.event));
  }

  // --- v13: кулдаун разведения ---------------------------------------------
  // Блок повторяет состав v10-блока (те же животные в том же порядке
  // возрастания сырого id), поэтому при load id заведомо есть среди
  // loaded_animals_, а count совпадает с animal_rows_count. Формат:
  // u32 count + count × {u32 id, f32 breed_cooldown_days}.
  const std::uint32_t care_count = animal_rows_count;
  put(&care_count, sizeof(care_count));
  for (std::uint32_t i = 0; i < care_count; ++i) {
    const Animal& animal = *animal_rows[i];
    const std::uint32_t raw_id = animal_raw_id(animal.id);
    put(&raw_id, sizeof(raw_id));
    put(&animal.breed_cooldown_days, sizeof(animal.breed_cooldown_days));
  }

  // --- v14: M47-LOOP-01 (26 байт) -------------------------------------------
  // Порядок и размеры зафиксированы (см. kDemoStateVersionM47):
  //   0..1 u16 goal_mask (биты 0..13), 2 u8 tutorial_mask (биты 0..6),
  //   3 u8 tutorial_enabled, 4 u8 tutorial_step (0..6, 7 = -1),
  //   5 u8 difficulty (0..2), 6..9 u32 sc_player_digs, 10..13 u32
  //   sc_player_builds, 14..17 u32 sc_built_tiles, 18..21 u32
  //   sc_completed_jobs, 22..25 u32 sc_raid_survived.
  std::uint16_t goal_mask = 0;
  for (std::size_t i = 0; i < kGoalCount; ++i) {
    if (goal_done_[i]) {
      goal_mask = static_cast<std::uint16_t>(goal_mask | (1u << i));
    }
  }
  std::uint8_t tutorial_mask = 0;
  if (tutorial_enabled_) {
    for (std::size_t i = 0; i < kTutorialStepCount; ++i) {
      if (tutorial_done_[i]) {
        tutorial_mask = static_cast<std::uint8_t>(tutorial_mask | (1u << i));
      }
    }
  }
  const std::uint8_t tutorial_enabled_out = tutorial_enabled_ ? 1u : 0u;
  const std::uint8_t tutorial_step_out =
      (tutorial_enabled_ && tutorial_step_ >= 0 &&
       tutorial_step_ < static_cast<std::int64_t>(kTutorialStepCount))
          ? static_cast<std::uint8_t>(tutorial_step_)
          : static_cast<std::uint8_t>(7);
  const std::uint8_t difficulty_out = static_cast<std::uint8_t>(
      std::clamp(difficulty_index_, 0, static_cast<int>(kDifficultyCount) - 1));
  const auto counter_out = [](std::int64_t value) -> std::uint32_t {
    if (value <= 0) {
      return 0;
    }
    const std::int64_t max_value = static_cast<std::int64_t>(kDemoStateMaxM47Counter);
    return static_cast<std::uint32_t>(value > max_value ? max_value : value);
  };
  const std::uint32_t player_digs_out = counter_out(sc_player_digs_);
  const std::uint32_t player_builds_out = counter_out(sc_player_builds_);
  const std::uint32_t built_tiles_out = counter_out(sc_built_tiles_);
  const std::uint32_t completed_jobs_out = counter_out(sc_completed_jobs_);
  const std::uint32_t raid_survived_out = counter_out(sc_raid_survived_);
  put(&goal_mask, sizeof(goal_mask));
  put(&tutorial_mask, sizeof(tutorial_mask));
  put(&tutorial_enabled_out, sizeof(tutorial_enabled_out));
  put(&tutorial_step_out, sizeof(tutorial_step_out));
  put(&difficulty_out, sizeof(difficulty_out));
  put(&player_digs_out, sizeof(player_digs_out));
  put(&player_builds_out, sizeof(player_builds_out));
  put(&built_tiles_out, sizeof(built_tiles_out));
  put(&completed_jobs_out, sizeof(completed_jobs_out));
  put(&raid_survived_out, sizeof(raid_survived_out));

  // --- v15: M47-MAIN-BALANCE — склад еды fresh/stored (2 i64) ----------------
  // D-017: блок дописан в конец; 0..kFoodCap, сумма <= kFoodCap. Остаток
  // порчи ведер транзиентный (после load накопление идёт заново).
  const std::int64_t fresh_out = food_storage_.fresh();
  const std::int64_t stored_out = food_storage_.stored();
  put(&fresh_out, sizeof(fresh_out));
  put(&stored_out, sizeof(stored_out));

  // --- v16: M47-MAIN-FIRE — активные ячейки огня (D-011) -------------------
  // u32 count (<= kDemoStateMaxFireCells) + count × {i16 x, i16 y, i16 z,
  // f32 fuel}. Записи сортируются по (z, y, x) ради байт-детерминизма; пишутся
  // только живые ячейки (burning + fuel > 0). damp/hot_/tile_fuel_ не пишутся.
  std::vector<SavedFireCell> fire_rows;
  fire_rows.reserve(std::min<std::size_t>(fire_cells_.size(), kDemoStateMaxFireCells));
  for (const std::uint32_t key : fire_cells_) {
    const Vec3i pos{static_cast<std::int16_t>(key & 0xFFu),
                    static_cast<std::int16_t>((key >> 8u) & 0xFFu),
                    static_cast<std::int16_t>((key >> 16u) & 0xFFu)};
    if (!fire_.burning(pos)) {
      continue;
    }
    float fuel = fire_.fuel_at(pos);
    if (!(fuel > 0.0f)) {
      continue;
    }
    if (fuel > kDemoStateMaxFireFuel) {
      fuel = kDemoStateMaxFireFuel;
    }
    fire_rows.push_back(SavedFireCell{pos.x, pos.y, pos.z, fuel});
  }
  std::sort(fire_rows.begin(), fire_rows.end(),
            [](const SavedFireCell& lhs, const SavedFireCell& rhs) {
              if (lhs.z != rhs.z) {
                return lhs.z < rhs.z;
              }
              if (lhs.y != rhs.y) {
                return lhs.y < rhs.y;
              }
              return lhs.x < rhs.x;
            });
  if (fire_rows.size() > kDemoStateMaxFireCells) {
    fire_rows.resize(kDemoStateMaxFireCells);
  }
  const std::uint32_t fire_count_out = static_cast<std::uint32_t>(fire_rows.size());
  put(&fire_count_out, sizeof(fire_count_out));
  for (const SavedFireCell& row : fire_rows) {
    put(&row.x, sizeof(row.x));
    put(&row.y, sizeof(row.y));
    put(&row.z, sizeof(row.z));
    put(&row.fuel, sizeof(row.fuel));
  }
  return out.good();
}

bool NeonDepths::load_demo_state(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return false;
  }
  const auto get = [&in](void* data, std::size_t size) {
    in.read(static_cast<char*>(data), static_cast<std::streamsize>(size));
  };
  char magic[8] = {};
  get(magic, sizeof(magic));
  if (std::string(magic, sizeof(magic)) != "NDDEMO01") {
    return false;
  }
  std::uint32_t version = 0;
  get(&version, sizeof(version));
  loaded_state_version_ = 0;
  loaded_stock_valid_ = false;
  loaded_stock_stone_ = 0;
  loaded_stock_wood_ = 0;
  // M21-SAVE-02: новые поля v5 по умолчанию пусты; ниже их перезапишет v5.
  pending_event_ = colony_events::ColonyEvent{};
  pending_event_key_.clear();
  event_pending_ = false;
  event_log_.clear();
  memorial_.clear();
  sc_graves_ = 0;
  loaded_pending_valid_ = false;
  loaded_pending_event_ = colony_events::ColonyEvent{};
  loaded_pending_key_.clear();
  loaded_event_log_.clear();
  loaded_graves_.clear();
  loaded_farms_valid_ = false;
  loaded_farms_.clear();
  loaded_crops_valid_ = false;
  loaded_crops_.clear();
  loaded_family_valid_ = false;
  loaded_marriages_.clear();
  loaded_children_.clear();
  // M32-SAVE-05: рёбра v9 по умолчанию пусты; ниже их перезапишет блок v9.
  loaded_relations_valid_ = false;
  loaded_relations_.clear();
  // M33-SAVE-06: животные и культура v10 по умолчанию пусты; ниже их
  // перезапишет блок v10 (для v1–v9 он остаётся пустым).
  loaded_fauna_valid_ = false;
  loaded_animals_.clear();
  loaded_venues_.clear();
  // M34-SAVE-07: дела и сроки тюрьмы v11 по умолчанию пусты; ниже их
  // перезапишет блок v11 (для v1–v10 он остаётся пустым).
  loaded_justice_valid_ = false;
  loaded_cases_.clear();
  loaded_prison_valid_ = false;
  loaded_prison_until_.clear();
  // M36-SAVE-08: память v12 по умолчанию пуста; ниже её перезапишет блок v12
  // (для v1–v11 он остаётся пустым).
  loaded_memories_valid_ = false;
  loaded_memories_.clear();
  // M37-SAVE-09: кулдаун разведения v13 по умолчанию пуст; ниже его
  // перезапишет блок v13 (для v1–v12 он остаётся пустым).
  loaded_animal_care_valid_ = false;
  loaded_animal_cooldowns_.clear();
  // M47-LOOP-01: блок v14 по умолчанию пуст; для v1–v13 valid остаётся false
  // (difficulty = normal, обучение включено, цели/шаги пересчитаны от состояния).
  loaded_m47_valid_ = false;
  loaded_m47_goal_done_.fill(false);
  loaded_m47_tutorial_done_.fill(false);
  loaded_m47_tutorial_enabled_ = true;
  loaded_m47_difficulty_ = kDifficultyNormalIndex;
  loaded_m47_tutorial_step_ = -1;
  loaded_m47_player_digs_ = 0;
  loaded_m47_player_builds_ = 0;
  loaded_m47_built_tiles_ = 0;
  loaded_m47_completed_jobs_ = 0;
  loaded_m47_raid_survived_ = 0;
  // M47-MAIN-BALANCE: блок v15 (fresh/stored) по умолчанию отсутствует; для
  // v1–v14 load() возьмёт stored = sc_food, fresh = 0.
  loaded_food_balance_valid_ = false;
  loaded_food_fresh_ = 0;
  loaded_food_stored_ = 0;
  // M47-MAIN-FIRE: блок v16 по умолчанию отсутствует (v1–v15 — 0 горящих).
  loaded_fire_valid_ = false;
  loaded_fire_.clear();
  if (version != 1 && version != kDemoStateVersionVitals && version != kDemoStateVersionFood &&
      version != kDemoStateVersionStockpile && version != kDemoStateVersionEvents &&
      version != kDemoStateVersionFamily && version != kDemoStateVersionFarms &&
      version != kDemoStateVersionCrops && version != kDemoStateVersionRelations &&
      version != kDemoStateVersionFaunaCulture && version != kDemoStateVersionJustice &&
      version != kDemoStateVersionMemories && version != kDemoStateVersionAnimalCare &&
      version != kDemoStateVersionM47 && version != kDemoStateVersionBalance &&
      version != kDemoStateVersionFire) {
    return false;
  }
  loaded_state_version_ = version;
  get(&clock_.tick, sizeof(clock_.tick));
  get(&clock_.tick_in_day, sizeof(clock_.tick_in_day));
  get(&clock_.day, sizeof(clock_.day));
  get(&clock_.month, sizeof(clock_.month));
  get(&clock_.year, sizeof(clock_.year));
  get(&seed_, sizeof(seed_));
  std::int16_t surface = kDemoSurfaceZ;
  get(&surface, sizeof(surface));
  params_.surface_z = surface;
  get(&dig_count_, sizeof(dig_count_));
  std::uint8_t raid = 0;
  get(&raid, sizeof(raid));
  raid_active_ = raid != 0;

  const auto get_residents = [&get](std::vector<Resident>& list) {
    list.clear();
    std::uint32_t count = 0;
    get(&count, sizeof(count));
    if (count > kDemoStateMaxResidents) {
      return false;
    }
    list.resize(count);
    for (Resident& resident : list) {
      get(&resident.pos, sizeof(resident.pos));
      get(&resident.needs, sizeof(resident.needs));
      get(&resident.mood, sizeof(resident.mood));
      resident.thoughts.clear();
    }
    return true;
  };
  if (!get_residents(residents_) || !get_residents(raiders_)) {
    return false;
  }
  // M38-COMBAT-01: здоровье рейдеров в sidecar v13 не входит — после загрузки
  // все рейдеры снова целые, вектор параллелен raiders_ (load() при битом
  // sidecar очистит raiders_ и выровняет здоровье через reset_extra_systems).
  raider_health_.assign(raiders_.size(), kRaiderMaxHealth);

  props_.clear();
  std::uint32_t prop_count = 0;
  get(&prop_count, sizeof(prop_count));
  if (prop_count > 100000) {
    return false;
  }
  props_.resize(prop_count);
  for (DemoProp& prop : props_) {
    get(&prop.pos, sizeof(prop.pos));
    get(&prop.glyph, sizeof(prop.glyph));
    std::uint8_t fg = 0;
    get(&fg, sizeof(fg));
    prop.fg = static_cast<DfColor>(fg);
    std::uint16_t label_size = 0;
    get(&label_size, sizeof(label_size));
    prop.label.resize(label_size);
    if (label_size != 0) {
      get(prop.label.data(), label_size);
    }
  }
  std::int32_t counters[7] = {};
  get(counters, sizeof(counters));
  sc_ore_ = counters[0];
  sc_water_ = counters[1];
  sc_ruins_ = counters[2];
  sc_loot_ = counters[3];
  sc_power_ = counters[4];
  sc_machines_ = counters[5];
  sc_belts_ = counters[6];

  // v1: новый блок отсутствует — новые поля сбрасывает load() через
  // reset_extra_systems(), здесь только фиксируем версию.
  if (loaded_state_version_ < kDemoStateVersionVitals) {
    return in.good();
  }

  // --- v2: здоровье/раны жителей ------------------------------------------
  std::uint32_t vitals_count = 0;
  get(&vitals_count, sizeof(vitals_count));
  if (vitals_count > kDemoStateMaxResidents || vitals_count != residents_.size()) {
    return false; // битый sidecar: тело-план и residents_ разошлись
  }
  resident_vitals_.clear();
  resident_vitals_.resize(vitals_count);
  for (ResidentVitals& vitals : resident_vitals_) {
    vitals.body = body::build_body(showcase_body_plan());
    std::uint8_t dead = 0;
    get(&dead, sizeof(dead));
    vitals.dead = dead != 0;
    get(&vitals.death_tick, sizeof(vitals.death_tick));
    Health& health = vitals.health;
    get(&health.blood, sizeof(health.blood));
    get(&health.pain, sizeof(health.pain));
    get(&health.shock, sizeof(health.shock));
    get(&health.consciousness, sizeof(health.consciousness));
    get(&health.oxygen, sizeof(health.oxygen));
    get(&health.temperature_dk, sizeof(health.temperature_dk));
    get(&health.dizziness, sizeof(health.dizziness));
    get(&health.nausea, sizeof(health.nausea));
    get(&health.grime, sizeof(health.grime));
    health.blood = std::clamp(health.blood, 0.0f, 1.0f);
    health.pain = std::clamp(health.pain, 0.0f, 1.0f);
    health.shock = std::clamp(health.shock, 0.0f, 1.0f);
    health.consciousness = std::clamp(health.consciousness, 0.0f, 1.0f);

    std::uint32_t wound_count = 0;
    get(&wound_count, sizeof(wound_count));
    if (wound_count > kDemoStateMaxWounds) {
      return false;
    }
    health.wounds.resize(wound_count);
    for (Wound& wound : health.wounds) {
      get(&wound, sizeof(wound));
    }
    std::uint32_t condition_count = 0;
    get(&condition_count, sizeof(condition_count));
    if (condition_count > kDemoStateMaxConditions) {
      return false;
    }
    health.conditions.resize(condition_count);
    for (Condition& condition : health.conditions) {
      get(&condition, sizeof(condition));
    }
    std::uint32_t part_count = 0;
    get(&part_count, sizeof(part_count));
    if (part_count > kDemoStateMaxParts) {
      return false;
    }
    for (std::uint32_t p = 0; p < part_count; ++p) {
      std::uint8_t tissue_count = 0;
      get(&tissue_count, sizeof(tissue_count));
      if (tissue_count > kMaxTissueLayers) {
        return false;
      }
      for (std::uint8_t layer = 0; layer < tissue_count; ++layer) {
        float integrity = 1.0f;
        get(&integrity, sizeof(integrity));
        if (p < vitals.body.parts.size() && layer < vitals.body.parts[p].tissue_count) {
          vitals.body.parts[p].tissues[layer].integrity = std::clamp(integrity, 0.0f, 1.0f);
        }
      }
    }
  }

  // --- v2: счётчики витрины M11-INT-01/04 ---------------------------------
  get(&sc_deaths_, sizeof(sc_deaths_));
  get(&sc_treated_, sizeof(sc_treated_));
  get(&sc_stock_ore_, sizeof(sc_stock_ore_));
  get(&sc_stock_bars_, sizeof(sc_stock_bars_));
  get(&sc_bars_smelted_, sizeof(sc_bars_smelted_));
  get(&sc_smelt_waste_, sizeof(sc_smelt_waste_));
  get(&sc_smelters_, sizeof(sc_smelters_));
  get(&loaded_trade_days_, sizeof(loaded_trade_days_));

  // v2 и старше: запасов еды/воды в файле нет — load() выставит стартовые.
  if (loaded_state_version_ < kDemoStateVersionFood) {
    sc_food_stock_ = kFoodStart;
    sc_water_stock_ = kWaterStart;
    sc_fed_ = 0;
    sc_watered_ = 0;
    return in.good();
  }
  // --- v3: запасы еды/воды и счётчики кормления ----------------------------
  get(&sc_food_stock_, sizeof(sc_food_stock_));
  get(&sc_water_stock_, sizeof(sc_water_stock_));
  get(&sc_fed_, sizeof(sc_fed_));
  get(&sc_watered_, sizeof(sc_watered_));
  sc_food_stock_ = std::clamp<std::int64_t>(sc_food_stock_, 0, kFoodCap);
  sc_water_stock_ = std::clamp<std::int64_t>(sc_water_stock_, 0, kWaterCap);

  // v3 и старше: склада в файле нет — load() выставит стартовые 300/100.
  if (loaded_state_version_ < kDemoStateVersionStockpile) {
    loaded_stock_valid_ = false;
    return in.good();
  }
  // --- v4: содержимое склада ----------------------------------------------
  std::uint32_t stone = 0;
  std::uint32_t wood = 0;
  get(&stone, sizeof(stone));
  get(&wood, sizeof(wood));
  loaded_stock_stone_ = stone;
  loaded_stock_wood_ = wood;
  loaded_stock_valid_ = true;

  // v4 и старше: петиции/журнала/могил в файле нет — они уже сброшены выше.
  if (loaded_state_version_ < kDemoStateVersionEvents) {
    return in.good();
  }
  // --- v5: петиция, журнал событий и могилы --------------------------------
  const auto get_string = [&get](std::string& out) {
    std::uint16_t size = 0;
    get(&size, sizeof(size));
    if (size > kDemoStateMaxString) {
      return false;
    }
    out.assign(size, '\0');
    if (size != 0) {
      get(out.data(), size);
    }
    return true;
  };

  std::uint8_t pending = 0;
  get(&pending, sizeof(pending));
  if (pending != 0) {
    std::uint16_t kind = 0;
    get(&kind, sizeof(kind));
    if (kind >= static_cast<std::uint16_t>(colony_events::ColonyEventKind::Count)) {
      return false; // битый файл: неизвестный вид события
    }
    std::uint32_t day = 0;
    get(&day, sizeof(day));
    FactionId faction = 0;
    get(&faction, sizeof(faction));
    std::uint16_t people = 0;
    get(&people, sizeof(people));
    std::uint8_t severity = 0;
    get(&severity, sizeof(severity));
    std::string key;
    if (!get_string(key)) {
      return false;
    }
    loaded_pending_event_ = colony_events::ColonyEvent{};
    loaded_pending_event_.kind = static_cast<colony_events::ColonyEventKind>(kind);
    loaded_pending_event_.day = day;
    loaded_pending_event_.faction = faction;
    loaded_pending_event_.people = people;
    loaded_pending_event_.severity = static_cast<std::uint8_t>(
        std::clamp<int>(severity, static_cast<int>(colony_events::kMinSeverity),
                        static_cast<int>(colony_events::kMaxSeverity)));
    loaded_pending_event_.decision = colony_events::ColonyDecision::Pending;
    loaded_pending_key_ = std::move(key);
    loaded_pending_valid_ = true;
  }

  std::uint32_t log_count = 0;
  get(&log_count, sizeof(log_count));
  if (log_count > kDemoStateMaxLogLines) {
    return false; // event_log_ держит не больше 5 строк
  }
  event_log_.clear();
  for (std::uint32_t i = 0; i < log_count; ++i) {
    std::string note;
    if (!get_string(note)) {
      return false;
    }
    loaded_event_log_.push_back(std::move(note));
  }

  std::uint32_t grave_count = 0;
  get(&grave_count, sizeof(grave_count));
  if (grave_count > kDemoStateMaxGraves) {
    return false; // могильник витрины вмещает 1024 записи
  }
  loaded_graves_.clear();
  loaded_farms_valid_ = false;
  loaded_farms_.clear();
  loaded_crops_valid_ = false;
  loaded_crops_.clear();
  loaded_family_valid_ = false;
  loaded_marriages_.clear();
  loaded_children_.clear();
  for (std::uint32_t i = 0; i < grave_count; ++i) {
    Grave grave;
    if (!get_string(grave.name)) {
      return false;
    }
    get(&grave.year, sizeof(grave.year));
    std::uint16_t cause = 0;
    get(&cause, sizeof(cause));
    grave.cause = cause < static_cast<std::uint16_t>(GraveCause::Count)
                      ? static_cast<GraveCause>(cause)
                      : GraveCause::Unknown;
    get(&grave.site, sizeof(grave.site));
    grave.deceased = kNoEntity; // сущности после load живут заново
    loaded_graves_.push_back(std::move(grave));
  }

  // v5 и старше: браков/детей в файле нет — семьи пересоздаются пустыми.
  if (loaded_state_version_ < kDemoStateVersionFamily) {
    loaded_family_valid_ = false;
    return in.good();
  }
  // --- v6: браки и дети ----------------------------------------------------
  const auto residents_count = static_cast<std::uint32_t>(residents_.size());
  std::uint32_t marriage_count = 0;
  get(&marriage_count, sizeof(marriage_count));
  if (marriage_count > kDemoStateMaxMarriages || marriage_count > residents_count) {
    return false; // битый файл: пар больше, чем жителей
  }
  loaded_marriages_.clear();
  loaded_marriages_.reserve(marriage_count);
  std::unordered_set<std::uint32_t> married_ids;
  married_ids.reserve(static_cast<std::size_t>(marriage_count) * 2u);
  for (std::uint32_t i = 0; i < marriage_count; ++i) {
    SavedMarriage marriage;
    get(&marriage.a, sizeof(marriage.a));
    get(&marriage.b, sizeof(marriage.b));
    if (marriage.a >= residents_count || marriage.b >= residents_count ||
        marriage.a == marriage.b) {
      return false;
    }
    if (married_ids.count(marriage.a) != 0 || married_ids.count(marriage.b) != 0) {
      return false; // один житель в двух браках: битый v6-блок
    }
    married_ids.insert(marriage.a);
    married_ids.insert(marriage.b);
    loaded_marriages_.push_back(marriage);
  }

  std::uint32_t child_count = 0;
  get(&child_count, sizeof(child_count));
  if (child_count > residents_count) {
    return false; // битый файл: детей больше, чем жителей
  }
  loaded_children_.clear();
  loaded_children_.reserve(child_count);
  std::unordered_set<std::uint32_t> child_ids;
  child_ids.reserve(child_count);
  for (std::uint32_t i = 0; i < child_count; ++i) {
    SavedChild child;
    get(&child.child, sizeof(child.child));
    get(&child.mother, sizeof(child.mother));
    get(&child.father, sizeof(child.father));
    get(&child.age_days, sizeof(child.age_days));
    if (child.child >= residents_count) {
      return false;
    }
    if (child.mother != 0xFFFFFFFFu && child.mother >= residents_count) {
      return false;
    }
    if (child.father != 0xFFFFFFFFu && child.father >= residents_count) {
      return false;
    }
    if (child.mother == child.child || child.father == child.child) {
      return false; // ребёнок не может быть своим родителем
    }
    if (!child_ids.insert(child.child).second) {
      return false; // повтор ребёнка в v6-блоке
    }
    loaded_children_.push_back(child);
  }
  loaded_family_valid_ = true;

  // v6 и старше: грядок в файле нет — farms_ останется пустым.
  if (loaded_state_version_ < kDemoStateVersionFarms) {
    loaded_farms_valid_ = false;
    return in.good();
  }
  // --- v7: ключи грядок ----------------------------------------------------
  std::uint32_t farm_count = 0;
  get(&farm_count, sizeof(farm_count));
  if (farm_count > kDemoStateMaxFarms) {
    return false; // битый файл: грядок больше, чем витрина сохраняет
  }
  loaded_farms_.clear();
  loaded_farms_.reserve(farm_count);
  for (std::uint32_t i = 0; i < farm_count; ++i) {
    std::uint32_t key = 0;
    get(&key, sizeof(key));
    const int fx = static_cast<int>(key & 0xFFu);
    const int fy = static_cast<int>((key >> 8u) & 0xFFu);
    const int fz = static_cast<int>((key >> 16u) & 0xFFu);
    // Ключ вне текущего мира — битый файл (мир мог измениться, но не порядок
    // осей); заодно отсекаем мусор в старших битах.
    if (fx >= world_.size.x || fy >= world_.size.y || fz >= world_.size.z) {
      return false;
    }
    loaded_farms_.push_back(key);
  }
  loaded_farms_valid_ = true;

  // v7 и старше: состояний культур в файле нет — грядки досадит load().
  if (loaded_state_version_ < kDemoStateVersionCrops) {
    loaded_crops_valid_ = false;
    return in.good();
  }
  // --- v8: состояние грядок ------------------------------------------------
  std::uint32_t crop_count = 0;
  get(&crop_count, sizeof(crop_count));
  if (crop_count > kDemoStateMaxFarms) {
    return false; // битый файл: грядок больше, чем витрина сохраняет
  }
  loaded_crops_.clear();
  loaded_crops_.reserve(crop_count);
  // M32-SAVE-05: save пишет каждую грядку один раз; повтор ключа — битый файл,
  // а не повод молча перезаписать запись (порядок/состояние стали бы чужими).
  std::unordered_set<std::uint32_t> crop_keys;
  crop_keys.reserve(crop_count);
  for (std::uint32_t i = 0; i < crop_count; ++i) {
    SavedCrop crop;
    get(&crop.key, sizeof(crop.key));
    get(&crop.flags, sizeof(crop.flags));
    get(&crop.planted_tick, sizeof(crop.planted_tick));
    get(&crop.growth, sizeof(crop.growth));
    const int cx = static_cast<int>(crop.key & 0xFFu);
    const int cy = static_cast<int>((crop.key >> 8u) & 0xFFu);
    const int cz = static_cast<int>((crop.key >> 16u) & 0xFFu);
    if (cx >= world_.size.x || cy >= world_.size.y || cz >= world_.size.z) {
      return false; // ключ вне мира: битый файл, как и в v7
    }
    if (crop.flags > 3u) {
      return false; // неизвестная комбинация флагов (1 mature | 2 dead)
    }
    // NaN не проходит сравнение и тоже отсекается.
    if (!(crop.growth >= 0.0f && crop.growth <= 1.0f)) {
      return false;
    }
    if (crop.planted_tick == 0) {
      return false; // 0 — «не посеяно», в файле таких записей быть не должно
    }
    if (!crop_keys.insert(crop.key).second) {
      return false; // ключ уже встречался: дубликат в v8-блоке
    }
    loaded_crops_.push_back(crop);
  }
  loaded_crops_valid_ = true;

  // v8 и старше: блока отношений/беременности/навыков детей в файле нет —
  // отношения останутся пустыми, семьи восстанавливаются веткой v6.
  if (loaded_state_version_ < kDemoStateVersionRelations) {
    loaded_relations_valid_ = false;
    return in.good();
  }
  // --- v9: отношения, состояние браков и навыки детей ----------------------
  // Рёбра: индексы в residents_, opinion -100..100, flags — любая маска u8.
  // Битые индексы/мнение/self-edge — reject всего sidecar, как у v7/v8.
  std::uint32_t relation_count = 0;
  get(&relation_count, sizeof(relation_count));
  if (relation_count > kDemoStateMaxRelations) {
    return false; // битый файл: рёбер больше, чем витрина сохраняет
  }
  loaded_relations_.clear();
  loaded_relations_.reserve(relation_count);
  std::unordered_set<std::uint64_t> relation_keys;
  relation_keys.reserve(relation_count);
  for (std::uint32_t i = 0; i < relation_count; ++i) {
    SavedRelation edge;
    get(&edge.a, sizeof(edge.a));
    get(&edge.b, sizeof(edge.b));
    get(&edge.opinion, sizeof(edge.opinion));
    get(&edge.flags, sizeof(edge.flags));
    if (edge.a >= residents_count || edge.b >= residents_count || edge.a == edge.b) {
      return false; // индекс вне жителей или ребро-петля
    }
    if (edge.opinion < RelationshipGraph::kMinOpinion ||
        edge.opinion > RelationshipGraph::kMaxOpinion) {
      return false; // мнение вне -100..100
    }
    const std::uint64_t edge_key = (static_cast<std::uint64_t>(edge.a) << 32u) | edge.b;
    if (!relation_keys.insert(edge_key).second) {
      return false; // повтор ребра (a,b): битый v9-блок
    }
    loaded_relations_.push_back(edge);
  }
  loaded_relations_valid_ = true;

  // Браки: те же записи в том же порядке, что в v6-блоке. Носитель
  // беременности — индекс одного из партнёров или 0xFFFFFFFF.
  std::uint32_t marriage_state_count = 0;
  get(&marriage_state_count, sizeof(marriage_state_count));
  if (marriage_state_count != loaded_marriages_.size()) {
    return false; // блоки v6 и v9 разошлись: порядок записей потерян
  }
  for (SavedMarriage& marriage : loaded_marriages_) {
    get(&marriage.days_married, sizeof(marriage.days_married));
    get(&marriage.married_tick, sizeof(marriage.married_tick));
    get(&marriage.expectant, sizeof(marriage.expectant));
    get(&marriage.pregnancy_days, sizeof(marriage.pregnancy_days));
    if (marriage.expectant != 0xFFFFFFFFu && marriage.expectant != marriage.a &&
        marriage.expectant != marriage.b) {
      return false; // носитель беременности вне пары
    }
    if (marriage.expectant == 0xFFFFFFFFu && marriage.pregnancy_days != 0) {
      return false; // беременность без носителя
    }
    if (marriage.days_married > 10'000'000u || marriage.pregnancy_days > 100'000u) {
      return false; // мусорные дни брака/беременности
    }
  }

  // Дети: те же записи, что в v6-блоке, плюс фокус (id 1..38), флаги смерти
  // родителей (1 mother_dead, 2 father_dead) и 38 треков опыта. Мусорный опыт
  // (> kDemoStateMaxChildSkillXp) — reject, как битые индексы/флаги.
  std::uint32_t child_state_count = 0;
  get(&child_state_count, sizeof(child_state_count));
  if (child_state_count != loaded_children_.size()) {
    return false; // блоки v6 и v9 разошлись
  }
  for (SavedChild& child : loaded_children_) {
    get(&child.focus, sizeof(child.focus));
    get(&child.flags, sizeof(child.flags));
    if (child.focus < 1u || child.focus > static_cast<std::uint8_t>(kSkillCount)) {
      return false; // неизвестный фокусный навык
    }
    if (child.flags > 3u) {
      return false; // неизвестные флаги (1 mother_dead | 2 father_dead)
    }
    for (std::size_t i = 0; i < kSkillCount; ++i) {
      get(&child.xp[i], sizeof(child.xp[i]));
      if (child.xp[i] > kDemoStateMaxChildSkillXp) {
        return false; // мусор в треке навыка
      }
    }
    if (child.age_days > 10'000'000u) {
      return false; // мусорный возраст ребёнка
    }
  }

  // v9 и старше: блока животных/культуры в файле нет — после load системы
  // пересоздаются setup_tamed_animals()/setup_culture().
  if (loaded_state_version_ < kDemoStateVersionFaunaCulture) {
    loaded_fauna_valid_ = false;
    return in.good();
  }
  // --- v10: домашние животные и места культуры -----------------------------
  // Животные: count <= 512 (M37-SAVE-09; AnimalParams::max_animals = 500),
  // kind < AnimalKind::Count, role < 3 (Wild+1), доли 0..1 (NaN тоже
  // отсекается: сравнение с NaN ложно), flags <= 3, позиция в границах мира.
  // id — сырой u32, дубликат — битый файл (add() молча отверг бы второго
  // зверя, и счётчик разошёлся бы с файлом).
  constexpr std::uint8_t kVenueKindCount = static_cast<std::uint8_t>(VenueKind::Count);
  std::uint32_t animal_count = 0;
  get(&animal_count, sizeof(animal_count));
  if (animal_count > kDemoStateMaxFauna) {
    return false; // битый файл: зверей больше, чем витрина сохраняет
  }
  loaded_animals_.clear();
  loaded_animals_.reserve(animal_count);
  std::unordered_set<std::uint32_t> animal_ids;
  animal_ids.reserve(animal_count);
  for (std::uint32_t i = 0; i < animal_count; ++i) {
    SavedAnimal animal;
    get(&animal.id, sizeof(animal.id));
    get(&animal.kind, sizeof(animal.kind));
    get(&animal.role, sizeof(animal.role));
    get(&animal.health01, sizeof(animal.health01));
    get(&animal.hunger01, sizeof(animal.hunger01));
    get(&animal.tameness01, sizeof(animal.tameness01));
    get(&animal.flags, sizeof(animal.flags));
    get(&animal.pos, sizeof(animal.pos));
    if (animal.id == static_cast<std::uint32_t>(kNoEntity)) {
      return false; // kNoEntity — не животное, add() тоже отверг бы
    }
    if (animal.kind >= static_cast<std::uint8_t>(AnimalKind::Count) ||
        animal.role >= kAnimalRoleCount) {
      return false; // неизвестный вид/роль
    }
    if (!(animal.health01 >= 0.0f && animal.health01 <= 1.0f) ||
        !(animal.hunger01 >= 0.0f && animal.hunger01 <= 1.0f) ||
        !(animal.tameness01 >= 0.0f && animal.tameness01 <= 1.0f)) {
      return false; // доли вне 0..1 (включая NaN)
    }
    if (animal.flags > 3u) {
      return false; // неизвестные флаги (1 tame | 2 guarding)
    }
    if (!world_.in_bounds(animal.pos)) {
      return false; // позиция вне мира: битый файл
    }
    if (!animal_ids.insert(animal.id).second) {
      return false; // повтор id в v10-блоке
    }
    loaded_animals_.push_back(animal);
  }

  // Места культуры: count <= 64, kind < VenueKind::Count, quality01 0..1,
  // upkeep конечный 0..kMaxVenueUpkeepPerDay (NaN/отрицательный/+inf/выше
  // потолка — reject sidecar, D-020), active 0/1, позиция в границах мира.
  // id не пишутся: add_venue() выдаст их по порядку файла.
  std::uint32_t venue_count = 0;
  get(&venue_count, sizeof(venue_count));
  if (venue_count > kDemoStateMaxVenues) {
    return false; // битый файл: мест больше, чем витрина сохраняет
  }
  loaded_venues_.clear();
  loaded_venues_.reserve(venue_count);
  for (std::uint32_t i = 0; i < venue_count; ++i) {
    SavedVenue venue;
    get(&venue.kind, sizeof(venue.kind));
    get(&venue.quality01, sizeof(venue.quality01));
    get(&venue.upkeep, sizeof(venue.upkeep));
    get(&venue.active, sizeof(venue.active));
    get(&venue.pos, sizeof(venue.pos));
    if (venue.kind >= kVenueKindCount) {
      return false; // неизвестный вид места культуры
    }
    if (!(venue.quality01 >= 0.0f && venue.quality01 <= 1.0f)) {
      return false; // качество вне 0..1 (включая NaN)
    }
    // D-020: отрицательное/NaN/+inf и значение выше потолка одного места —
    // битый sidecar (reject целиком). Потолок один с CultureSystem
    // (kMaxUpkeep = 1e6), поэтому мод-сейв с upkeep > 1000 (в пределах
    // потолка) загружается без потери значения.
    if (!std::isfinite(venue.upkeep) || venue.upkeep < 0.0f ||
        venue.upkeep > kMaxVenueUpkeepPerDay) {
      return false;
    }
    if (venue.active > 1u) {
      return false; // active — только 0/1
    }
    if (!world_.in_bounds(venue.pos)) {
      return false; // позиция вне мира: битый файл
    }
    loaded_venues_.push_back(venue);
  }
  loaded_fauna_valid_ = true;

  // v10 и старше: блока правосудия в файле нет — дела/сроки остаются пустыми.
  if (loaded_state_version_ < kDemoStateVersionJustice) {
    loaded_justice_valid_ = false;
    loaded_prison_valid_ = false;
    return in.good();
  }
  // --- v11: дела правосудия и сроки тюрьмы ---------------------------------
  // Дела: тип/приговор, damage 0..1, тик, индексы участников (-1 — внешний или
  // отсутствует), свидетели (индексы) и улики (DefId). Всё проверяется до
  // restore_case: битый файл отвергается целиком.
  std::uint32_t saved_case_count = 0;
  get(&saved_case_count, sizeof(saved_case_count));
  if (saved_case_count > kDemoStateMaxJusticeCases) {
    return false; // дел больше, чем витрина сохраняет
  }
  loaded_cases_.clear();
  loaded_cases_.reserve(saved_case_count);
  for (std::uint32_t i = 0; i < saved_case_count; ++i) {
    SavedJusticeCase saved;
    std::uint8_t type = 0;
    std::uint8_t verdict = 0;
    get(&type, sizeof(type));
    get(&verdict, sizeof(verdict));
    get(&saved.damage, sizeof(saved.damage));
    get(&saved.tick, sizeof(saved.tick));
    get(&saved.accused_index, sizeof(saved.accused_index));
    get(&saved.victim_index, sizeof(saved.victim_index));
    if (type >= static_cast<std::uint8_t>(CrimeType::Count) ||
        verdict >= static_cast<std::uint8_t>(Verdict::Count)) {
      return false;
    }
    if (saved.accused_index < kSavedNoResident ||
        saved.accused_index >= static_cast<std::int32_t>(residents_count) ||
        saved.victim_index < kSavedNoResident ||
        saved.victim_index >= static_cast<std::int32_t>(residents_count)) {
      return false;
    }
    if (!(saved.damage >= 0.0f && saved.damage <= 1.0f)) {
      return false;
    }
    std::uint8_t witness_count = 0;
    get(&witness_count, sizeof(witness_count));
    if (witness_count > kMaxWitnesses) {
      return false;
    }
    saved.witnesses.resize(witness_count);
    for (std::int32_t& witness : saved.witnesses) {
      get(&witness, sizeof(witness));
      if (witness < 0 || witness >= static_cast<std::int32_t>(residents_count)) {
        return false;
      }
    }
    std::uint8_t evidence_count = 0;
    get(&evidence_count, sizeof(evidence_count));
    if (evidence_count > kMaxEvidence) {
      return false;
    }
    saved.evidence.resize(evidence_count);
    for (DefId& evidence : saved.evidence) {
      get(&evidence, sizeof(evidence));
      if (evidence == kInvalidDef) {
        return false;
      }
    }
    saved.type = type;
    saved.verdict = verdict;
    loaded_cases_.push_back(std::move(saved));
  }
  std::uint32_t prison_count = 0;
  get(&prison_count, sizeof(prison_count));
  if (prison_count != residents_count) {
    return false; // блок сроков не совпал с населением
  }
  loaded_prison_until_.resize(prison_count);
  for (Tick& until : loaded_prison_until_) {
    get(&until, sizeof(until));
  }
  loaded_justice_valid_ = true;
  loaded_prison_valid_ = true;

  // v11 и старше: блока памяти в файле нет — воспоминаний нет, граф после
  // load содержит только рёбра v9.
  if (loaded_state_version_ < kDemoStateVersionMemories) {
    loaded_memories_valid_ = false;
    return in.good();
  }
  // --- v12: память социальных событий --------------------------------------
  // Формат: u32 count + count × {u32 a, u32 b, i16 weight, Tick tick, u8 event}.
  // Проверки: count <= 100000, индексы < residents_count, a != b, weight 1..100,
  // event < SocialEvent::Count, повтор (a, b) — reject (M37-SAVE-09): одна
  // запись на пару, иначе record_memory обновил бы её и счётчик разошёлся бы с
  // файлом. Любой мусор — reject всего sidecar, как у v7–v11: после load
  // память применяется через record_memory, и невалидная запись молча
  // потерялась бы.
  std::uint32_t memory_count = 0;
  get(&memory_count, sizeof(memory_count));
  if (memory_count > kDemoStateMaxRelationMemories) {
    return false; // битый файл: воспоминаний больше, чем витрина сохраняет
  }
  loaded_memories_.clear();
  loaded_memories_.reserve(memory_count);
  std::unordered_set<std::uint64_t> memory_keys;
  memory_keys.reserve(memory_count);
  for (std::uint32_t i = 0; i < memory_count; ++i) {
    SavedMemory memory;
    get(&memory.a, sizeof(memory.a));
    get(&memory.b, sizeof(memory.b));
    get(&memory.weight, sizeof(memory.weight));
    get(&memory.tick, sizeof(memory.tick));
    get(&memory.event, sizeof(memory.event));
    if (memory.a >= residents_count || memory.b >= residents_count || memory.a == memory.b) {
      return false; // индекс вне жителей или память о себе
    }
    const std::uint64_t key =
        (static_cast<std::uint64_t>(memory.a) << 32u) | static_cast<std::uint64_t>(memory.b);
    if (!memory_keys.insert(key).second) {
      return false; // повтор (a, b) в v12-блоке
    }
    if (memory.weight < 1 || memory.weight > kMaxMemoryWeight) {
      return false; // вес вне 1..100
    }
    if (memory.event >= static_cast<std::uint8_t>(SocialEvent::Count)) {
      return false; // неизвестное социальное событие
    }
    loaded_memories_.push_back(memory);
  }
  loaded_memories_valid_ = true;

  // v12 и старше: блока кулдауна в файле нет — животные восстанавливаются как
  // раньше (breed_cooldown_days = 0).
  if (loaded_state_version_ < kDemoStateVersionAnimalCare) {
    loaded_animal_care_valid_ = false;
    return in.good();
  }
  // --- v13: кулдаун разведения ---------------------------------------------
  // Формат: u32 count + count × {u32 id, f32 breed_cooldown_days}. Проверки:
  // count <= 512, id есть среди загруженных животных (v10-блок пишет тот же
  // набор в том же порядке), повтор id — reject, кулдаун 0..10000 (NaN
  // отсекается тем же сравнением). Иначе reject всего sidecar: find() молча
  // не применил бы запись, и кулдаун разошёлся бы с файлом.
  std::uint32_t care_count = 0;
  get(&care_count, sizeof(care_count));
  if (care_count != animal_count) {
    return false; // блок кулдаунов разошёлся с блоком животных
  }
  if (care_count > kDemoStateMaxFauna) {
    return false; // битый файл: записей больше, чем животных в v10-блоке
  }
  loaded_animal_cooldowns_.clear();
  loaded_animal_cooldowns_.reserve(care_count);
  std::unordered_set<std::uint32_t> care_ids;
  care_ids.reserve(care_count);
  for (std::uint32_t i = 0; i < care_count; ++i) {
    SavedAnimalCare care;
    get(&care.id, sizeof(care.id));
    get(&care.breed_cooldown_days, sizeof(care.breed_cooldown_days));
    if (animal_ids.count(care.id) == 0) {
      return false; // кулдаун для животного, которого нет в v10-блоке
    }
    if (!care_ids.insert(care.id).second) {
      return false; // повтор id в v13-блоке
    }
    if (!(care.breed_cooldown_days >= 0.0f &&
          care.breed_cooldown_days <= kDemoStateMaxBreedCooldownDays)) {
      return false; // кулдаун вне 0..10000 (включая NaN)
    }
    loaded_animal_cooldowns_.push_back(care);
  }
  loaded_animal_care_valid_ = true;

  // v13 и старше: блока M47 в файле нет — значения по умолчанию (normal,
  // обучение включено, цели/шаги пересчитываются от состояния в load()).
  if (loaded_state_version_ < kDemoStateVersionM47) {
    loaded_m47_valid_ = false;
    return in.good();
  }
  // --- v14: M47-LOOP-01 (цели/обучение/сложность/счётчики) ------------------
  // Формат: u16 goal_mask (биты 0..13), u8 tutorial_mask (биты 0..6),
  // u8 tutorial_enabled (0/1), u8 tutorial_step (0..6, 7 = -1), u8 difficulty
  // (0..2), u32 sc_player_digs, u32 sc_player_builds, u32 sc_built_tiles,
  // u32 sc_completed_jobs, u32 sc_raid_survived. Любой мусор — reject всего
  // sidecar (как v7–v13): старшие биты масок, шаг >7, difficulty >2,
  // счётчик >1e9.
  std::uint16_t goal_mask = 0;
  std::uint8_t tutorial_mask = 0;
  std::uint8_t tutorial_enabled = 0;
  std::uint8_t tutorial_step = 0;
  std::uint8_t difficulty = 0;
  std::uint32_t m47_counters[5] = {};
  get(&goal_mask, sizeof(goal_mask));
  get(&tutorial_mask, sizeof(tutorial_mask));
  get(&tutorial_enabled, sizeof(tutorial_enabled));
  get(&tutorial_step, sizeof(tutorial_step));
  get(&difficulty, sizeof(difficulty));
  get(m47_counters, sizeof(m47_counters));
  const std::uint32_t goal_mask_limit = (1u << kGoalCount) - 1u;
  if (static_cast<std::uint32_t>(goal_mask) > goal_mask_limit) {
    return false; // битый файл: старший бит маски целей >13
  }
  if ((tutorial_mask & static_cast<std::uint8_t>(~((1u << kTutorialStepCount) - 1u))) != 0u) {
    return false; // битый файл: старший бит маски обучения >6
  }
  if (tutorial_enabled > 1u) {
    return false; // enabled — только 0/1
  }
  if (tutorial_step > 7u) {
    return false; // шаг обучения: 0..6 или 7 (завершено/выключено)
  }
  // M47-LOOP-01 (ревью, D-017): строгая согласованность enabled/mask/step.
  //   * enabled=0: обучение выключено → mask=0, step=7 (-1);
  //   * enabled=1, step 0..6: mask — префикс закрытых шагов ((1<<step)-1);
  //   * enabled=1, step=7 (-1): закрыты все 7 шагов (mask=0x7F).
  if (tutorial_enabled == 0u) {
    if (tutorial_mask != 0u || tutorial_step != 7u) {
      return false;
    }
  } else {
    const std::uint8_t all_done_mask = static_cast<std::uint8_t>((1u << kTutorialStepCount) - 1u);
    // tutorial_step уже проверен (<=7): 7 = завершено (-1), 0..6 = активный шаг.
    const std::uint8_t expected_mask =
        tutorial_step == 7u ? all_done_mask : static_cast<std::uint8_t>((1u << tutorial_step) - 1u);
    if (tutorial_mask != expected_mask) {
      return false; // маска не соответствует сохранённому шагу
    }
  }
  if (difficulty >= kDifficultyCount) {
    return false; // сложность вне calm/normal/harsh
  }
  for (const std::uint32_t value : m47_counters) {
    if (value > kDemoStateMaxM47Counter) {
      return false; // счётчик > 1e9
    }
  }
  if (!in.good()) {
    return false; // обрезанный v14-блок
  }
  for (std::size_t i = 0; i < kGoalCount; ++i) {
    loaded_m47_goal_done_[i] = (goal_mask & static_cast<std::uint16_t>(1u << i)) != 0u;
  }
  for (std::size_t i = 0; i < kTutorialStepCount; ++i) {
    loaded_m47_tutorial_done_[i] = (tutorial_mask & static_cast<std::uint8_t>(1u << i)) != 0u;
  }
  loaded_m47_tutorial_enabled_ = tutorial_enabled != 0u;
  loaded_m47_tutorial_step_ = tutorial_step == 7u ? static_cast<std::int64_t>(-1)
                                                  : static_cast<std::int64_t>(tutorial_step);
  loaded_m47_difficulty_ = static_cast<int>(difficulty);
  loaded_m47_player_digs_ = static_cast<std::int64_t>(m47_counters[0]);
  loaded_m47_player_builds_ = static_cast<std::int64_t>(m47_counters[1]);
  loaded_m47_built_tiles_ = static_cast<std::int64_t>(m47_counters[2]);
  loaded_m47_completed_jobs_ = static_cast<std::int64_t>(m47_counters[3]);
  loaded_m47_raid_survived_ = static_cast<std::int64_t>(m47_counters[4]);
  loaded_m47_valid_ = true;

  // v14 и старше: блока склада fresh/stored в файле нет — load() возьмёт
  // stored = прочитанный sc_food, fresh = 0.
  if (loaded_state_version_ < kDemoStateVersionBalance) {
    loaded_food_balance_valid_ = false;
    return in.good();
  }
  // --- v15: M47-MAIN-BALANCE — fresh/stored (2 i64) -------------------------
  // D-017: строгий reject при мусоре — отрицательные значения, > kFoodCap,
  // сумма > kFoodCap или обрезанный блок. Остаток порчи ведер в файл не входит.
  std::int64_t fresh_saved = 0;
  std::int64_t stored_saved = 0;
  get(&fresh_saved, sizeof(fresh_saved));
  get(&stored_saved, sizeof(stored_saved));
  if (!in.good()) {
    return false;
  }
  if (fresh_saved < 0 || stored_saved < 0 || fresh_saved > kFoodCap || stored_saved > kFoodCap ||
      stored_saved > kFoodCap - fresh_saved) {
    return false;
  }
  loaded_food_fresh_ = fresh_saved;
  loaded_food_stored_ = stored_saved;
  loaded_food_balance_valid_ = true;

  // v15 и старше: блока огня в файле нет — 0 активных ячеек.
  if (loaded_state_version_ < kDemoStateVersionFire) {
    loaded_fire_valid_ = false;
    return in.good();
  }
  // --- v16: M47-MAIN-FIRE — активные ячейки огня (D-011) -------------------
  // Строгий reject всего sidecar: count > cap, позиция вне мира, fuel
  // NaN/<=0/>1e6, повтор позиции или обрезанный блок.
  std::uint32_t fire_count = 0;
  get(&fire_count, sizeof(fire_count));
  if (!in.good() || fire_count > kDemoStateMaxFireCells) {
    return false;
  }
  loaded_fire_.clear();
  loaded_fire_.reserve(fire_count);
  std::unordered_set<std::uint32_t> fire_seen;
  fire_seen.reserve(fire_count);
  for (std::uint32_t i = 0; i < fire_count; ++i) {
    SavedFireCell row;
    get(&row.x, sizeof(row.x));
    get(&row.y, sizeof(row.y));
    get(&row.z, sizeof(row.z));
    get(&row.fuel, sizeof(row.fuel));
    if (!in.good()) {
      return false;
    }
    const Vec3i pos{row.x, row.y, row.z};
    if (!world_.in_bounds(pos)) {
      return false;
    }
    if (!std::isfinite(row.fuel) || !(row.fuel > 0.0f) || row.fuel > kDemoStateMaxFireFuel) {
      return false;
    }
    if (!fire_seen.insert(farm_key(row.x, row.y, row.z)).second) {
      return false; // дубликат позиции в v16-блоке
    }
    loaded_fire_.push_back(row);
  }
  loaded_fire_valid_ = true;
  return in.good();
}

void NeonDepths::set_io_message(std::string message) {
  io_message_ = std::move(message);
}

void NeonDepths::highlight_scene(void* user, Vec3i tile, GlyphInstance& glyph) {
  const auto* self = static_cast<const NeonDepths*>(user);
  if (self == nullptr) {
    return;
  }

  // 0) DF-террейн (M12-MAIN-01): тип/материал/жидкость. SiteTile после
  //    normalize потерян, поэтому решаем по Tile::type + material + liquid.
  if (self->world_.in_bounds(tile)) {
    const Tile& base = self->world_.at(tile);
    // M27-INT-01: ферма рисуется '♣' поверх любого проходимого тайла; M31-INT-01
    // цвет — состояние культуры: зрелая ждёт сбора, погибшая серая.
    const std::uint32_t key = farm_key(tile.x, tile.y, tile.z);
    const auto farm = self->crops_.find(key);
    const bool farm_mature = farm != self->crops_.end() && farm->second.mature;
    const bool farm_dead = farm != self->crops_.end() && farm->second.dead;
    const bool is_farm = self->farms_.count(key) != 0 || farm != self->crops_.end();
    const bool water = base.liquid != 0 && base.liquid_level > 0;
    const bool grass = !water && tile.z == site_surface_z(self->params_) &&
                       base.type == kTileTypeFloor &&
                       (base.material == static_cast<std::uint16_t>(SiteMaterial::Soil) ||
                        base.material == static_cast<std::uint16_t>(SiteMaterial::Loam) ||
                        base.material == static_cast<std::uint16_t>(SiteMaterial::Clay) ||
                        base.material == static_cast<std::uint16_t>(SiteMaterial::Sand));
    if (is_farm) {
      // В палитре DF нет LightYellow: ближайший светлый жёлтый — Yellow.
      glyph.glyph = 0x2663; // ♣ грядка
      glyph.fg = static_cast<std::uint8_t>(
          farm_dead ? DfColor::DarkGray : (farm_mature ? DfColor::Yellow : DfColor::LightGreen));
      glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
      glyph.flags = 0;
    } else if (water) {
      glyph.glyph = 0x2248; // ≈
      glyph.fg = static_cast<std::uint8_t>(DfColor::LightBlue);
      // В палитре DF нет DarkBlue: глубокая вода отличается жирностью.
      glyph.bg = static_cast<std::uint8_t>(DfColor::Blue);
      glyph.flags = base.liquid_level >= 4 ? kGlyphFlagBold : 0;
    } else if (base.material == static_cast<std::uint16_t>(SiteMaterial::Wood)) {
      glyph.glyph = 0x2660; // ♠ дерево
      glyph.fg = static_cast<std::uint8_t>(DfColor::Green);
      glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
      glyph.flags = 0;
    } else if (material_is_ore(base.material)) {
      glyph.glyph = '*';
      glyph.fg = static_cast<std::uint8_t>(
          base.material == static_cast<std::uint16_t>(SiteMaterial::Coal) ? DfColor::Brown
                                                                          : DfColor::Yellow);
      glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
      glyph.flags = 0;
    } else if (base.type == kTileTypeDoor) {
      glyph.glyph = '+'; // дверь (M23-INT-01)
      glyph.fg = static_cast<std::uint8_t>(DfColor::Brown);
      glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
      glyph.flags = 0;
    } else if (base.type == kTileTypeRamp) {
      glyph.glyph = '>'; // лестница/пандус
      glyph.fg = static_cast<std::uint8_t>(DfColor::White);
      glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
      glyph.flags = 0;
    } else if (base.type == kTileTypeWall) {
      glyph.glyph = '#'; // стена/валун
      glyph.fg = static_cast<std::uint8_t>(DfColor::Gray);
      glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
      glyph.flags = 0;
    } else if (grass) {
      glyph.glyph = '"';
      glyph.fg = static_cast<std::uint8_t>(DfColor::Green);
      glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
      glyph.flags = 0;
    } else {
      glyph.glyph = '.'; // пол/пустота
      glyph.fg = static_cast<std::uint8_t>(DfColor::DarkGray);
      glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
      glyph.flags = 0;
    }
  }

  // 1) Витрина: машины/конвейеры/руда/вода/руины/угрозы. Props рисуются
  //    первыми, чтобы живой юнит на том же тайле был виден поверх маркера.
  for (const DemoProp& prop : self->props_) {
    const Vec3i& pos = prop.pos;
    if (pos.x != tile.x || pos.y != tile.y || pos.z != tile.z) {
      continue;
    }
    glyph.glyph = static_cast<std::uint16_t>(static_cast<unsigned char>(prop.glyph));
    glyph.fg = static_cast<std::uint8_t>(prop.fg);
    glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
    glyph.flags = kGlyphFlagBold | kGlyphFlagOverlay;
    break;
  }

  // 1b) Приёмник ленты (M11-INT-04): плавильня сразу за концом сегмента.
  if (self->smelter_placed_ && self->smelter_pos_.x == tile.x && self->smelter_pos_.y == tile.y &&
      self->smelter_pos_.z == tile.z) {
    glyph.glyph = '&';
    glyph.fg = static_cast<std::uint8_t>(DfColor::Red);
    glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
    glyph.flags = kGlyphFlagBold | kGlyphFlagOverlay;
  }

  // 1c) M47-MAIN-FIRE: слой огня/дыма/мокрости. Горит — «▲» (Yellow при
  //     intensity >= 0.5, иначе Red), дым на негорящем — ':', мокрый
  //     негорящий не-водный — bg Blue без смены глифа/fg. Юниты/фауна
  //     рисуются позже и остаются видны поверх.
  if (self->world_.in_bounds(tile)) {
    const Tile& fire_tile = self->world_.at(tile);
    if (self->fire_.burning(tile)) {
      const float intensity = self->fire_.intensity_at(tile);
      glyph.glyph = 0x25B2; // ▲
      glyph.fg = static_cast<std::uint8_t>(intensity >= kFireHotIntensity01 ? DfColor::Yellow
                                                                            : DfColor::Red);
      glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
      glyph.flags = kGlyphFlagBold;
    } else {
      if (fire_tile.gas == kShowcaseSmokeGasId && fire_tile.gas_conc > 0) {
        glyph.glyph = 0x3A; // ':'
        glyph.fg = static_cast<std::uint8_t>(
            fire_tile.gas_conc >= kFireSmokeGrayConc ? DfColor::Gray : DfColor::DarkGray);
        glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
        glyph.flags = 0;
      }
      const bool water = fire_tile.liquid != 0 && fire_tile.liquid_level > 0;
      if (!water && self->fire_.damp_water(self->world_, tile) > 0.0f) {
        glyph.bg = static_cast<std::uint8_t>(DfColor::Blue);
      }
    }
  }

  // 2) Предметы на живой ленте: '*' поверх terrain/props.
  if (self->belts_) {
    for (std::size_t s = 0; s < self->belts_->segment_count(); ++s) {
      const BeltSegment* segment = self->belts_->segment(static_cast<std::uint32_t>(s));
      if (segment == nullptr) {
        continue;
      }
      for (int slot = 0; slot < belts::segment_slots(*segment); ++slot) {
        const ItemStack& stack = segment->slots[static_cast<std::size_t>(slot)];
        if (!belts::occupied(stack)) {
          continue;
        }
        const int tile_step = slot / belts::kSlotsPerTile;
        Vec3i pos = segment->start;
        if (segment->direction == 0) {
          pos.x = static_cast<std::int16_t>(pos.x + tile_step);
        } else if (segment->direction == 1) {
          pos.y = static_cast<std::int16_t>(pos.y + tile_step);
        } else if (segment->direction == 2) {
          pos.x = static_cast<std::int16_t>(pos.x - tile_step);
        } else {
          pos.y = static_cast<std::int16_t>(pos.y - tile_step);
        }
        if (pos.x == tile.x && pos.y == tile.y && pos.z == tile.z) {
          glyph.glyph = '*';
          glyph.fg = static_cast<std::uint8_t>(DfColor::Brown);
          glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
          glyph.flags = kGlyphFlagBold | kGlyphFlagOverlay;
          break;
        }
      }
    }
  }

  // 2b) Фауна (M11-INT-05): deer 'a', boar 'b', wolf 'w' — только живые, поверх
  //     props и ленты, но под жителями (ниже — ранний return на юните).
  for (const WildAnimal& animal : self->animals_) {
    if (!animal.alive) {
      continue;
    }
    const Vec3i& pos = animal.pos;
    if (pos.x != tile.x || pos.y != tile.y || pos.z != tile.z) {
      continue;
    }
    if (animal.species == kSpeciesWolf) {
      glyph.glyph = 'w';
      glyph.fg = static_cast<std::uint8_t>(DfColor::LightRed);
    } else if (animal.species == kSpeciesBoar) {
      glyph.glyph = 'b';
      glyph.fg = static_cast<std::uint8_t>(DfColor::Brown);
    } else {
      glyph.glyph = 'a';
      glyph.fg = static_cast<std::uint8_t>(DfColor::LightGreen);
    }
    glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
    glyph.flags = kGlyphFlagBold | kGlyphFlagOverlay;
    break;
  }

  // 2c) Домашние животные и места культуры (M32-INT-03). Рисуются поверх
  //     террейна/ленты, но под жителями и рейдерами.
  for (const Animal& tamed : self->tamed_animals_.animals()) {
    if (tamed.pos.x != tile.x || tamed.pos.y != tile.y || tamed.pos.z != tile.z) {
      continue;
    }
    switch (tamed.kind) {
    case AnimalKind::Goat:
      glyph.glyph = 'g';
      glyph.fg = static_cast<std::uint8_t>(DfColor::Gray);
      break;
    case AnimalKind::Chicken:
      glyph.glyph = 'c';
      glyph.fg = static_cast<std::uint8_t>(DfColor::Yellow);
      break;
    case AnimalKind::Dog:
      glyph.glyph = tamed.tame ? 'D' : 'd';
      glyph.fg = static_cast<std::uint8_t>(tamed.tame ? DfColor::White : DfColor::Brown);
      break;
    case AnimalKind::Wolf:
    case AnimalKind::Count:
      glyph.glyph = '?';
      glyph.fg = static_cast<std::uint8_t>(DfColor::Gray);
      break;
    }
    glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
    glyph.flags = kGlyphFlagBold | kGlyphFlagOverlay;
    break;
  }
  for (const Venue& venue : self->culture_.venues()) {
    if (venue.pos.x != tile.x || venue.pos.y != tile.y || venue.pos.z != tile.z) {
      continue;
    }
    switch (venue.kind) {
    case VenueKind::Shrine:
      glyph.glyph = 'H';
      glyph.fg = static_cast<std::uint8_t>(DfColor::White);
      break;
    case VenueKind::Tavern:
      glyph.glyph = 't';
      glyph.fg = static_cast<std::uint8_t>(DfColor::Yellow);
      break;
    case VenueKind::Art:
      glyph.glyph = 'A';
      glyph.fg = static_cast<std::uint8_t>(DfColor::Magenta);
      break;
    case VenueKind::Count:
      glyph.glyph = '?';
      glyph.fg = static_cast<std::uint8_t>(DfColor::Gray);
      break;
    }
    glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
    glyph.flags = kGlyphFlagBold | kGlyphFlagOverlay;
    break;
  }

  // 3) Жители: '☺' (игрок белым, остальные LightCyan), погибший — '%';
  //    рейдер '☻' LightRed (M12-MAIN-01, DF-глифы).
  for (std::size_t i = 0; i < self->residents_.size(); ++i) {
    const Vec3i& pos = self->residents_[i].pos;
    if (pos.x != tile.x || pos.y != tile.y || pos.z != tile.z) {
      continue;
    }
    const bool dead = i < self->resident_vitals_.size() && self->resident_vitals_[i].dead;
    glyph.glyph = dead ? '%' : 0x263A; // ☺
    glyph.fg = dead ? static_cast<std::uint8_t>(DfColor::DarkGray)
                    : (i == 0 ? static_cast<std::uint8_t>(DfColor::White)
                              : static_cast<std::uint8_t>(DfColor::LightCyan));
    glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
    glyph.flags = kGlyphFlagBold | kGlyphFlagOverlay;
    return;
  }

  // 3) Рейдеры стоят на месте: '☻' (☻) красным.
  for (const Resident& raider : self->raiders_) {
    const Vec3i& pos = raider.pos;
    if (pos.x != tile.x || pos.y != tile.y || pos.z != tile.z) {
      continue;
    }
    glyph.glyph = 0x263B; // ☻
    glyph.fg = static_cast<std::uint8_t>(DfColor::LightRed);
    glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
    glyph.flags = kGlyphFlagBold | kGlyphFlagOverlay;
    return;
  }
}

void initialize_neon_depths_module(godot::ModuleInitializationLevel level) {
  if (level != godot::MODULE_INITIALIZATION_LEVEL_SCENE) {
    return;
  }
  GDREGISTER_CLASS(NeonDepths);
}

void uninitialize_neon_depths_module(godot::ModuleInitializationLevel level) {
  (void)level;
}

} // namespace

} // namespace nd

extern "C" {

// Точка входа GDExtension. Имя обязано совпадать с entry_symbol в
// godot/neon_depths.gdextension.
GDExtensionBool GDE_EXPORT neon_depths_library_init(
    GDExtensionInterfaceGetProcAddress get_proc_address, GDExtensionClassLibraryPtr library,
    GDExtensionInitialization* initialization) {
  godot::GDExtensionBinding::InitObject init_object(get_proc_address, library, initialization);
  init_object.register_initializer(&nd::initialize_neon_depths_module);
  init_object.register_terminator(&nd::uninitialize_neon_depths_module);
  init_object.set_minimum_library_initialization_level(godot::MODULE_INITIALIZATION_LEVEL_SCENE);
  return init_object.init();
}

} // extern "C"
