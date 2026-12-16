#pragma once

// ---------------------------------------------------------------------------
// src/world/fire/fire_system.hpp — огонь, дым и тепло на тайлах (M9-FIRE-02).
//
// Зона: src/world/fire/** (AGENTS.md §2). Заголовок внутренний: контракт
// world.hpp описывает только Tile/Chunk/World, поэтому `FireSystem` — API
// модуля world, а не контракт. Сим и его системы получают результат через
// `events()` и сами переопубликовывают его в EventBus (EventId — зона core).
//
// Модель (docs/SPEC.md §16, docs/PERFORMANCE.md §2 «Огонь и дым», 1 мс):
//   * шаг 1 Гц (SystemRate::Hz1); `update()` копит dt и запускает шаги ровно
//     по `FireOptions::tick_seconds` (по умолчанию 1 с), `tick()` — один шаг;
//   * активное множество — только горящие тайлы (`cells_`); спящих нет, шаг
//     стоит O(активных тайлов * 6 соседей);
//   * горючесть задаётся `MaterialFireProps` (ignition_k + flammability) либо
//     выводится из `MaterialDef::ignition_k` через `set_registry()`;
//     ignition_k == 0 — материал не горит никогда (камень, металл);
//   * пока в тайле есть топливо, он горит: топливо убывает, температура
//     (`Tile::temperature_dk`) растёт, дым пишется в `Tile::gas/gas_conc`;
//   * по 6-соседству сначала идёт теплопередача (доля разницы температур),
//     затем бросок flammability: сосед загорается, только если его температура
//     дошла до его ignition_k; так огонь "прогревает" путь, а не телепортирует;
//   * вода (жидкость нужного вида с liquid_level >= порога) тушит тайл, тратит
//     единицу уровня жидкости и остужает тайл;
//   * выгорание (fuel == 0) убирает тайл из активного множества, порождает
//     событие BurnedOut и (для твёрдой конструкции) Collapsed — модуль
//     конструкций решает, что именно обрушится; по умолчанию выгоревший тайл
//     теряет material/type (иначе он бы загорался заново бесконечно);
//   * ожог: пока тайл горячее `burn_hazard_dk`, событие BurnHazard уходит
//     один раз за жизнь ячейки, чтобы health/sim не считали его каждый тик;
//   * тепло и дым идут только негорящим соседям: горящий сосед уже имеет
//     собственный источник тепла и дыма, а передача огня проверяется отдельно.
//
// M9-FIRE-02 добавляет:
//   * ветер (`set_wind()`, мировые оси x/y в м/с — те же единицы, что у
//     WeatherSystem::wind()): вероятность передать огонь соседу умножается на
//     1 + wind_spread_gain * dot(направление на соседа, направление ветра) *
//     min(1, |ветер| / wind_full_speed_mps), зажатую в
//     [wind_min_factor, wind_max_factor]. Вертикальные соседи от ветра не
//     зависят. При нулевом ветре множитель ровно 1 — поведение M9-FIRE-01;
//   * дым уносит по ветру: прирост концентрации соседа масштабируется тем же
//     дот-произведением (wind_smoke_gain, wind_smoke_max_factor); после
//     выгорания/тушения дым рассеивается по smoke_fade_per_tick за шаг;
//   * топливо тайла (`set_tile_fuel()`): явное значение перекрывает
//     MaterialFireProps::fuel; 0 = «топлива нет» — такой тайл загорается, но
//     гаснет на первом шаге (BurnedOut) и не принимает огонь от соседей;
//   * стены (`kFireTileFlagBlocking`, бит 0 `Tile::flags`) и мокрые тайлы
//     (вода с liquid_level >= порога) непроницаемы для огня: сквозь них не
//     идут ни воспламенение, ни дым, ни тепло. Камень не горит и без флага
//     (ignition_k == 0), флаг закрывает случай явно горючего материала стены.
//
// M46-FIRE-01 добавляет (внутренний API, контракт world.hpp не меняется):
//   * мягкое воспламенение: шанс соседа растёт с перегревом над ignition_k
//     (ignition_heat_gain/ignition_heat_range_dk). Красный тайл зажигается
//     охотнее, чем едва дошедший до порога, но надбавка асимптотическая и не
//     доводит шанс до 1 при flammability < 1; при flammability = 1 поведение
//     прежнее (шанс всё равно 1);
//   * конвекцию: вверх (z+) огонь идёт вероятнее (асимптотическая надбавка
//     convective_up_gain), вниз — с множителем convective_down_factor; дым
//     поднимается (smoke_rise_factor) и слабее опускается (smoke_sink_factor).
//     Горизонталь по-прежнему зависит только от ветра;
//   * пожарных: `douse()` льёт воду на тайл — остужает его, копит «мокрость»
//     до douse_max_water и тушит горящий тайл, когда воды накопилось на
//     douse_extinguish_water (эта порция списывается из мокрости: douse(1.0)
//     при дефолтах тушит без остатка, douse(2.0) — тушит и оставляет 1.0
//     firebreak). Мокрый тайл не зажигается (firebreak) ни от соседа, ни
//     ручным ignite() без force; мокрость испаряется по
//     damp_evaporation_per_tick, список ограничен max_damp_tiles; причина
//     отказа douse() доступна в douse_with_result() (DouseResult);
//   * повтор ожога: BurnHazard повторяется каждые burn_hazard_repeat_ticks,
//     пока тайл остаётся горячее порога; 0 (по умолчанию) — один раз за жизнь
//     ячейки, как было до M46-FIRE-01. Периодический ожог — opt-in: без
//     потребителя он только забивает очередь событий.
//
// M47-FIRE-01 добавляет (внутренний API, контракт world.hpp не меняется):
//   * остывание прогретых тайлов: FireOptions::cooldown_dk_per_s (dk/s,
//     default 0 — прежнее поведение M9/M46, тайл остаётся горячим) и
//     max_hot_tiles (default 16384, 0 — остывание выключено); список hot_
//     хранит негорящие тайлы выше kRoomTemperatureDk (прогретые conduct,
//     выгоревшие/потушенные, политые douse) и охлаждает их на
//     cooldown_dk_per_s * dt за шаг до комнаты; горящие ячейки (index_ != 0)
//     остывание не трогает;
//   * O(1) доступ к damp_/hot_/tile_fuel_ в горячем пути соседей: плотные
//     векторы + открытая адресация SlotMap (без binary search в цикле);
//   * пустой шаг (0 ячеек, 0 мокрости, 0 горячих, 0 рассеиваемого дыма,
//     0 переопределений топлива) выходит до ensure_grid(): index_ не
//     выделяется до первого ignite()/douse()/set_tile_fuel(), ticks_ растёт.
//
// Память: индекс «тайл -> ячейка» — плотный массив int32 по размеру сетки
// (4 байта на тайл: 50 МБ для 256x256x192). Ячейки — компактный вектор,
// который растёт только под активные тайлы; горячие тайлы — плотный вектор
// HotEntry + SlotMap (не более max_hot_tiles); битовые карты damp/fuel-zero и
// dirty-чанков — 1 бит на тайл/чанк (растут вместе с index_ в ensure_grid).
// После прогрева шаг не аллоцирует.
//
// Сборка: cmake --build build/tasks/M9-FIRE-02 --target world_fire
// Тесты:  ctest --test-dir build/tasks/M9-FIRE-02 -R world_fire
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/world.hpp"

namespace nd {

// Один шаг автомата огня — 1 с (SystemRate::Hz1 = 20 базовых тиков 20 Гц).
inline constexpr float kFireTickSeconds = 1.0f;

// Максимум шагов за один update(): защита от «спирали», если вызывающий отдал
// огромный dt (пауза, отладчик, загрузка). Остаток dt сбрасывается.
inline constexpr int kFireMaxStepsPerUpdate = 8;

// Порог ожога по умолчанию: 60 °C (333.2 K). Тайл горячее опасен для существ.
inline constexpr std::uint16_t kFireBurnHazardDk = 3332;

// Предел очереди событий между вызовами events(). Дальше события считаются в
// dropped_events(): очередь не растёт без границы, если вызывающий её не читает.
inline constexpr std::size_t kFireMaxQueuedEvents = 65536;

// Бит `Tile::flags` «непроницаемый тайл» (стена/камень). Значение совпадает с
// path_cost.hpp, gas_system.hpp и pressure_system.hpp (бит 0); межмодульный
// include из src/<module>/** запрещён (AGENTS.md §2), поэтому константа
// продублирована здесь.
inline constexpr std::uint16_t kFireTileFlagBlocking = 1u << 0;

// «Топливо тайла не задано» для set_tile_fuel()/tile_fuel(). Любое значение
// <= kNoTileFuel снимает переопределение.
inline constexpr float kNoTileFuel = -1.0f;

// Предел списка «затухающих» дымовых тайлов (M9-FIRE-02): после пожара дым
// рассеивается только по этому списку. Дальше новые позиции не добавляются —
// дым просто остаётся до следующего пожара, зато очередь не растёт без границы.
inline constexpr std::size_t kFireMaxFadingSmoke = 16384;

// Предел списка «мокрых» тайлов, созданных douse() (M46-FIRE-01). Список
// разреженный и отсортированный по slot: без пожарных он пуст и ничего не
// стоит, а верхняя граница не даёт пожарной команде залить весь мир.
inline constexpr std::size_t kFireMaxDampTiles = 16384;

// Предел списка горячих негорящих тайлов, которые остывают к комнатной
// температуре (M47-FIRE-01). При переполнении новые тайлы не регистрируются
// (не остывают), список не растёт.
inline constexpr std::size_t kFireMaxHotTiles = 16384;

// Ветер в мировых осях x/y, м/с — те же единицы и знаки, что у
// WeatherSystem::wind() (src/world/weather). z не учитывается: ветер задаёт
// преимущественное направление по горизонтали, вертикальное распространение
// остаётся изотропным.
struct FireWind {
  float x = 0.0f;
  float y = 0.0f;
};

// Параметры горения одного материала. Значения задаёт content (data/*.json)
// или sim; контракт data.hpp MaterialDef::ignition_k — единственное поле,
// которое можно вывести автоматически.
struct MaterialFireProps {
  float ignition_k = 0.0f;    // K; 0 = невоспламеняемый
  float fuel = 0.0f;          // единицы топлива в тайле при воспламенении
  float burn_rate = 0.0f;     // единиц топлива за секунду при intensity = 1
  float heat_dk_per_s = 0.0f; // нагрев самого тайла за секунду при intensity = 1
  float flammability = 0.0f;  // 0..1; вероятность передать огонь соседу
};

// Настройки автомата. Меняются между тиками, в тике только читаются.
struct FireOptions {
  float tick_seconds = kFireTickSeconds; // шаг автомата, с
  float conduction = 0.25f;              // доля разницы температур, уходящая соседу за шаг
  float spread_chance = 1.0f;            // общий множитель вероятности передачи огня
  std::uint16_t burn_hazard_dk = kFireBurnHazardDk;
  std::uint8_t smoke_per_tick = 12;         // прирост gas_conc в горящем тайле
  std::uint8_t smoke_spread = 3;            // прирост gas_conc у каждого соседа
  std::uint8_t extinguish_liquid_level = 2; // ниже порога вода не тушит
  bool collapse_on_burnout = true;          // событие Collapsed для твёрдых тайлов
  bool consume_on_burnout = true;           // обнулять material/type выгоревшего тайла
  // --- ветер и рассеивание дыма (M9-FIRE-02) -------------------------------
  // Скорость (м/с), при которой ветер влияет на распространение полностью;
  // выше неё нормированная скорость остаётся 1. 0 отключает влияние ветра.
  float wind_full_speed_mps = 5.0f;
  float wind_spread_gain = 2.0f;        // вклад дот-произведения в вероятность передачи огня
  float wind_min_factor = 0.0f;         // нижняя граница множителя (0 = против ветра огонь не идёт)
  float wind_max_factor = 4.0f;         // верхняя граница множителя
  float wind_smoke_gain = 1.0f;         // вклад дот-произведения в перенос дыма
  float wind_smoke_max_factor = 3.0f;   // верхняя граница множителя дыма
  std::uint8_t smoke_fade_per_tick = 4; // убыль gas_conc у тайлов без огня за шаг
  // --- мягкое воспламенение и конвекция (M46-FIRE-01) ----------------------
  // Перегрев над ignition_k повышает шанс передачи огня, не доводя его до 1
  // при flammability < 1:
  //   g = ignition_heat_gain * min(1, overshoot_dk / ignition_heat_range_dk);
  //   chance += (1 - chance) * g / (1 + g).
  // Дефолт 2.0: перегрев на полдиапазона (1000 dk) поднимает шанс 0.5 -> 0.75,
  // на полный диапазон — до 0.833; пожар не становится неизбежным.
  // 0 в gain или range отключает надбавку (поведение M9-FIRE-02).
  float ignition_heat_gain = 2.0f;
  float ignition_heat_range_dk = 2000.0f;
  // Конвекция по вертикали: вверх (z+) — chance += (1 - chance) * g/(1+g),
  // где g = convective_up_gain (дефолт 1.0: 0.5 -> 0.75); вниз — chance *=
  // down_factor. 0 в up_gain отключает надбавку, down_factor = 1 — M9.
  // Горизонтальные соседи от этих полей не зависят: ими управляет ветер.
  float convective_up_gain = 1.0f;
  float convective_down_factor = 0.5f; // 0 = вниз огонь не идёт
  // Дым тянет вверх: множители к smoke_spread для z+ и z-.
  float smoke_rise_factor = 2.0f;
  float smoke_sink_factor = 0.5f;
  // --- пожарные и тушение (M46-FIRE-01) ------------------------------------
  // Одна единица воды из douse() остужает тайл на столько deci-kelvin.
  float douse_cooling_dk_per_unit = 1500.0f;
  // Сколько воды «мокрости» испаряется за шаг (умножается на dt шага).
  float damp_evaporation_per_tick = 0.25f;
  // Потолок мокрости одного тайла; <= 0 отключает douse().
  float douse_max_water = 8.0f;
  // Накопленная вода, достаточная, чтобы потушить горящий тайл. <= 0 —
  // douse() только остужает и создаёт firebreak, но не тушит.
  float douse_extinguish_water = 1.0f;
  // Предел числа мокрых тайлов; при переполнении новый douse() возвращает
  // DouseResult::Full (bool douse() — false), уже мокрые тайлы можно доливать.
  std::size_t max_damp_tiles = kFireMaxDampTiles;
  // --- остывание прогретых тайлов (M47-FIRE-01) -----------------------------
  // Скорость остывания негорящего тайла к kRoomTemperatureDk, dk/s.
  // 0 (по умолчанию) — прежнее поведение M9/M46: тайл остаётся горячим.
  float cooldown_dk_per_s = 0.0f;
  // Предел списка горячих негорящих тайлов; 0 — остывание выключено (новые
  // тайлы не регистрируются), при переполнении список не растёт.
  std::size_t max_hot_tiles = kFireMaxHotTiles;
  // --- ожоги (M46-FIRE-01) -------------------------------------------------
  // Пока тайл горячее burn_hazard_dk, BurnHazard повторяется с этим интервалом
  // (в шагах автомата). 0 (по умолчанию) — событие уходит один раз за жизнь
  // ячейки; периодический повтор включается явно (opt-in), чтобы не забивать
  // очередь событий kFireMaxQueuedEvents.
  std::uint16_t burn_hazard_repeat_ticks = 0;
};

// Что случилось с тайлом. Порядок — часть внутреннего API зоны (sim маппит его
// на свои EventId); новые значения добавлять перед Count.
enum class FireEventKind : std::uint8_t {
  Ignited = 0,      // тайл загорелся (включая ручной ignite)
  BurnHazard = 1,   // тайл стал опасен для существ (ожог)
  BurnedOut = 2,    // топливо кончилось
  Extinguished = 3, // потушено водой
  Collapsed = 4,    // выгоревшая конструкция потеряла несущую способность
  Count = 5,
};

// Событие огня за один шаг. Владелец — FireSystem, события валидны до
// clear_events()/reset(); копируйте то, что нужно хранить дольше.
struct FireEvent {
  Vec3i pos{};
  FireEventKind kind = FireEventKind::Ignited;
  std::uint16_t temperature_dk = 0; // температура тайла в момент события
  float fuel_left = 0.0f;           // остаток топлива (0 для потушенных)
};

// Результат douse()/douse_with_result() (M46-FIRE-01). Ok — вода принята;
// остальные значения объясняют, почему douse() вернул false.
enum class DouseResult : std::uint8_t {
  Ok = 0,        // вода принята (мокрость выросла и/или тайл потушен)
  Invalid = 1,   // units <= 0/NaN или позиция вне сетки
  Disabled = 2,  // douse_max_water <= 0 — тушение выключено настройками
  Full = 3,      // исчерпан max_damp_tiles: новый мокрый тайл не создаётся
  Saturated = 4, // тайл уже на потолке douse_max_water, вода ушла впустую
};

// Одна горящая ячейка. Вектор ячеек и есть активное множество тайлов.
// Параметры горения фиксируются при воспламенении: смена таблицы материалов
// во время пожара не «перезапускает» уже горящий тайл.
struct FireCell {
  Vec3i pos{};
  float fuel = 0.0f;          // остаток топлива, единицы
  float fuel_max = 1.0f;      // топливо при воспламенении (для интенсивности)
  float intensity = 1.0f;     // 0..1, доля скорости горения и тепла
  float burn_rate = 0.0f;     // единиц топлива за секунду при intensity = 1
  float heat_dk_per_s = 0.0f; // нагрев тайла за секунду при intensity = 1
  bool alive = true;
  bool hazard_reported = false;      // событие BurnHazard уже отправлено
  std::uint16_t hazard_cooldown = 0; // шагов до следующего BurnHazard (M46-FIRE-01)
};

// Автомат огня. Не копируется и не переносится: ячейки и плотный индекс
// держат внутренние указатели-индексы, а вызовы мутируют состояние.
class FireSystem {
public:
  FireSystem() = default;
  ~FireSystem() = default;
  FireSystem(const FireSystem&) = delete;
  FireSystem& operator=(const FireSystem&) = delete;
  FireSystem(FireSystem&&) = delete;
  FireSystem& operator=(FireSystem&&) = delete;

  // --- настройка -----------------------------------------------------------
  void set_options(const FireOptions& options) noexcept {
    options_ = options;
  }
  const FireOptions& options() const noexcept {
    return options_;
  }

  void set_seed(std::uint64_t seed) noexcept {
    rng_.state = seed;
  }

  // Дефолты для материалов, у которых не задан `set_material()`: берём
  // MaterialDef::ignition_k (0 = не горит) и типовые fuel/burn/heat.
  // Реестр заимствованный: он должен жить дольше системы.
  void set_registry(const Registry& registry);

  // Явные параметры материала. Перекрывают вывод из MaterialDef.
  void set_material(DefId material, const MaterialFireProps& props);

  // Вариант «прочитать»: nullptr для material == 0 и невоспламеняемых.
  // Указатель живёт до следующего set_material()/set_registry().
  const MaterialFireProps* material(DefId material);

  // Дым — GasId (Tile::gas — uint8; значения > 255 отключают дым).
  // 0 = дым не пишется.
  void set_smoke_gas(DefId gas) noexcept {
    smoke_gas_ = gas;
  }
  DefId smoke_gas() const noexcept {
    return smoke_gas_;
  }

  // Какая жидкость тушит. 0 = любая (единственная жидкость контента — вода).
  void set_water_fluid(DefId fluid) noexcept {
    water_fluid_ = fluid;
  }
  DefId water_fluid() const noexcept {
    return water_fluid_;
  }

  // --- ветер и топливо тайла (M9-FIRE-02) ----------------------------------
  // Ветер на текущий шаг; меняется между тиками (погода обновляет его 1 Гц).
  // При нулевом ветре распространение и дым ведут себя как до M9-FIRE-02.
  void set_wind(const FireWind& wind) noexcept {
    wind_ = wind;
  }
  void set_wind(float x_mps, float y_mps) noexcept {
    wind_ = FireWind{x_mps, y_mps};
  }
  const FireWind& wind() const noexcept {
    return wind_;
  }
  float wind_speed() const noexcept; // м/с, |(x, y)|

  // Явное топливо тайла в единицах. Перекрывает MaterialFireProps::fuel и
  // kForcedFuel при воспламенении. fuel <= kNoTileFuel снимает переопределение;
  // 0 — «топлива нет»: тайл загорается, но гаснет на первом шаге, а соседний
  // пожар такой тайл не зажигает. Переопределения привязаны к сетке: смена
  // размера мира (ensure_grid) их сбрасывает, как и активное множество.
  void set_tile_fuel(const World& world, Vec3i pos, float fuel);
  // kNoTileFuel, если переопределения нет или позиция вне текущей сетки.
  float tile_fuel(const World& world, Vec3i pos) const noexcept;
  std::size_t tile_fuel_overrides() const noexcept {
    return tile_fuel_.size();
  }

  // --- пожарные: тушение и firebreak (M46-FIRE-01) -------------------------
  // Вылить `units` воды на тайл. Вода остужает тайл, копится как «мокрость»
  // (мокрый тайл не зажигается) и тушит горящий тайл, когда её накопилось на
  // douse_extinguish_water; эта порция списывается из мокрости. Поэтому при
  // дефолтах douse(pos, 1.0) тушит тайл и не оставляет firebreak, а
  // douse(pos, 2.0) тушит и оставляет 1.0 мокрости — явная цена «залить».
  // false — вне сетки, units <= 0, douse отключён (douse_max_water <= 0),
  // исчерпан max_damp_tiles или тайл уже на потолке мокрости; точная причина —
  // в douse_with_result().
  bool douse(World& world, Vec3i pos, float units);
  // Тот же вызов с причиной отказа (M46-FIRE-01): молчаливый предел
  // max_damp_tiles и насыщение douse_max_water различимы вызывающим.
  DouseResult douse_with_result(World& world, Vec3i pos, float units);

  // Текущая мокрость тайла; 0, если он сухой или вне текущей сетки.
  float damp_water(const World& world, Vec3i pos) const noexcept;
  std::size_t damp_tiles() const noexcept {
    return damp_.size();
  }

  // Число негорящих горячих тайлов, которые остывают к комнате (<= max_hot_tiles).
  std::size_t hot_tiles() const noexcept {
    return hot_.size();
  }

  // --- запуск --------------------------------------------------------------
  // Зажигает тайл, если его материал горюч (или force). false — вне сетки,
  // уже горит или материал не горит без force.
  bool ignite(World& world, Vec3i pos, bool force = false);

  // Копит dt и запускает шаги по options().tick_seconds (1 Гц по умолчанию).
  void update(World& world, float dt_seconds);

  // Один шаг автомата (детерминизм в тестах и при фиксированном шаге sim).
  void tick(World& world);

  // --- состояние -----------------------------------------------------------
  std::uint32_t active_tiles() const noexcept {
    return static_cast<std::uint32_t>(cells_.size());
  }
  bool burning(Vec3i pos) const noexcept;

  // Остаток и интенсивность для горящего тайла; -1 для негорящего.
  float fuel_at(Vec3i pos) const noexcept;
  float intensity_at(Vec3i pos) const noexcept;

  const std::vector<FireEvent>& events() const noexcept {
    return events_;
  }
  void clear_events() noexcept {
    events_.clear();
  }
  std::uint32_t dropped_events() const noexcept {
    return dropped_events_;
  }

  std::uint64_t ticks() const noexcept {
    return ticks_;
  }
  std::uint64_t ignitions() const noexcept {
    return ignitions_;
  }
  std::uint64_t burnouts() const noexcept {
    return burnouts_;
  }
  std::uint64_t extinguishments() const noexcept {
    return extinguishments_;
  }

  // Сбрасывает активное множество, индекс, топливные переопределения, очередь
  // рассеивания дыма, события и статистику. Настройки (options, материалы,
  // реестр, seed, ветер) сохраняются — это «новый мир».
  void reset();

private:
  // Разрешённые параметры материала: публичные значения + порог в deci-kelvin
  // (чтобы не конвертировать K->dk на каждом соседе в тике).
  struct MaterialEntry {
    MaterialFireProps props{};
    std::uint16_t ignition_dk = 0;
    bool resolved = false;
    bool explicit_set = false;

    bool flammable() const noexcept {
      return ignition_dk != 0 && props.fuel > 0.0f;
    }
  };

  // Копия записи: by_material_ может вырасти при появлении нового материала,
  // поэтому ссылки через вызовы не держим.
  MaterialEntry entry_for(DefId material);

  // Переопределение топлива тайла. Dense-вектор без порядка + открытая
  // адресация slot -> index+1: поиск в горячем пути соседей O(1), а пустой
  // список (без set_tile_fuel) отсекается одной проверкой.
  struct TileFuelEntry {
    std::size_t slot = 0;
    float fuel = 0.0f;
  };

  // Мокрость тайла после douse(). Dense-вектор + открытая адресация
  // slot -> index+1: поиск firebreak в горячем пути соседей O(1) (в отличие от
  // binary search по 16k записей), испарение — линейный проход с swap-remove.
  struct DampEntry {
    std::size_t slot = 0;
    float water = 0.0f;
  };

  // Горячий негорящий тайл (M47-FIRE-01). Dense-вектор + открытая адресация
  // slot -> index+1: добавление/удаление O(1), без двоичного поиска в шаге;
  // позиция хранится рядом со slot, чтобы охлаждение не пересчитывало linear().
  struct HotEntry {
    std::size_t slot = 0;
    Tile* tile = nullptr;
    std::uint32_t chunk = 0;
  };

  // Хеш-индекс slot -> index+1 (0 = нет записи). Открытая адресация с
  // линейным пробированием и backward-shift удалением: без std::map и без
  // аллокаций в горячем пути (ёмкость растёт на вставках, не на тике).
  struct SlotMap {
    static constexpr std::size_t kEmpty = static_cast<std::size_t>(-1);
    std::vector<std::size_t> keys_;
    std::vector<std::uint32_t> values_;
    std::size_t count_ = 0;

    static std::size_t hash_key(std::size_t key) noexcept;
    void clear() noexcept;
    void reserve(std::size_t expected);
    std::uint32_t find(std::size_t key) const noexcept;
    void put(std::size_t key, std::uint32_t value);
    bool erase(std::size_t key) noexcept;

  private:
    void rehash(std::size_t min_capacity);
    void place(std::size_t key, std::uint32_t value) noexcept;
  };

  void step_once(World& world, float dt_seconds);
  void ensure_grid(const World& world);
  // Внутри шага dirty-флаг чанка ставится один раз (chunk-level bitset):
  // mark_dirty() дорогой, а 10k ячеек и их соседи делят десятки чанков.
  void mark_tile_dirty(World& world, Vec3i pos);

  bool in_grid(Vec3i p) const noexcept;
  std::size_t linear(Vec3i p) const noexcept;

  float lookup_tile_fuel(std::size_t slot) const noexcept;
  bool tile_fuel_zero_at(std::size_t slot) const noexcept;
  void set_tile_fuel_zero(std::size_t slot, bool zero) noexcept;
  float damp_water_at(std::size_t slot) const noexcept;
  bool damp_present_at(std::size_t slot) const noexcept;
  void set_damp_present(std::size_t slot, bool present) noexcept;
  void evaporate_damp(float dt_seconds);
  void erase_damp_at(std::size_t index);
  void cool_hot(World& world, float dt_seconds);
  void add_hot(Vec3i pos, std::size_t slot, Tile* tile);
  void remove_hot(std::size_t slot);
  void erase_hot_at(std::size_t index);
  void sync_hot(Vec3i pos, std::size_t slot, Tile& tile);
  bool blocking(const Tile& tile) const noexcept;
  // Множитель вероятности распространения для горизонтального соседа (dx,dy):
  // 1 + gain * dot * speed_norm, зажатый в [wind_min_factor, wind_max_factor].
  // dir_x/dir_y — единичное направление ветра, speed_norm — |ветер| в долях
  // wind_full_speed_mps (0..1), оба считаются один раз на шаг.
  float spread_wind_factor(int dx, int dy, float dir_x, float dir_y,
                           float speed_norm) const noexcept;
  // Множитель переноса дыма к соседу (dx,dy) — та же геометрия, другие границы.
  float smoke_wind_factor(int dx, int dy, float dir_x, float dir_y,
                          float speed_norm) const noexcept;

  bool liquid_extinguishes(const Tile& tile) const noexcept;
  bool add_smoke(Tile& tile, std::uint8_t amount) const noexcept;
  bool conduct(Tile& tile, std::uint16_t source_dk) const noexcept;
  void raise_temperature(Tile& tile, float delta_dk) const noexcept;

  // Рассеивание дыма после пожара и постановка тайлов в очередь рассеивания.
  void decay_smoke(World& world);
  void schedule_smoke_fade(Vec3i pos);

  // consume_liquid = false — воду уже учёл douse(); tile.liquid_level не трогаем.
  void extinguish(World& world, std::size_t cell_index, Tile& tile, bool consume_liquid);
  void burnout(World& world, std::size_t cell_index, Tile& tile);
  bool ignite_cell(World& world, Vec3i pos, const MaterialEntry& entry,
                   std::uint16_t temperature_dk);
  void compact();
  void remove_cell(std::size_t cell_index);
  void push_event(const FireEvent& event);

  FireOptions options_{};
  Rng rng_{};
  Registry registry_{};
  bool has_registry_ = false;

  DefId smoke_gas_ = kInvalidDef;
  DefId water_fluid_ = kInvalidDef;

  FireWind wind_{};

  std::vector<MaterialEntry> by_material_;

  // Топливо тайлов, заданное снаружи; dense-вектор, индекс — tile_fuel_map_.
  std::vector<TileFuelEntry> tile_fuel_;
  SlotMap tile_fuel_map_;
  // Битовая карта тайлов с переопределением топлива ровно 0: сосед в горячем
  // пути отсекается проверкой бита без hash-поиска (M47-FIRE-01).
  std::vector<std::uint64_t> tile_fuel_zero_bits_;

  // Мокрость после douse(); dense-вектор, индекс — damp_map_; пуста, если
  // пожарных нет.
  std::vector<DampEntry> damp_;
  SlotMap damp_map_;
  // Битовая карта присутствия мокрости: в горячем пути соседей достаточно
  // одного бита (все записи damp_ имеют water > 0) вместо hash-поиска.
  std::vector<std::uint64_t> damp_bits_;

  // Негорящие тайлы выше комнатной температуры (M47-FIRE-01); dense-вектор,
  // индекс — hot_map_; не больше max_hot_tiles. Tile* в HotEntry живёт, пока
  // жива сетка (смена размера/сброс очищают hot_), поэтому охлаждение не
  // зовёт World::at() на каждый тайл.
  std::vector<HotEntry> hot_;
  SlotMap hot_map_;
  // Список чанков, в которых есть hot_-тайлы: охлаждение помечает dirty
  // один раз на чанк, а не на каждый тайл (маркеры dirty у чанка общие).
  std::vector<std::uint32_t> hot_chunks_;
  std::vector<std::uint32_t> hot_chunk_counts_;
  std::vector<std::uint32_t> hot_chunk_slots_; // chunk -> index+1 в hot_chunks_
  std::size_t hot_chunks_x_ = 0;
  std::size_t hot_chunks_y_ = 0;
  std::size_t hot_chunks_z_ = 0;
  std::vector<std::uint64_t> dirty_bits_;
  bool in_step_ = false;

  // Активное множество и плотный индекс. index_[linear(p)] == cell index + 1,
  // 0 = тайл не горит.
  std::vector<FireCell> cells_;
  std::vector<std::int32_t> index_;
  Vec3i size_{};

  // Тайлы, где дым должен рассеяться (позиции, не ячейки). Список ограничен
  // kFireMaxFadingSmoke и очищается на reset()/смене сетки.
  std::vector<Vec3i> fading_smoke_;

  std::vector<FireEvent> events_;
  std::uint32_t dropped_events_ = 0;

  float accumulator_ = 0.0f;
  std::uint64_t ticks_ = 0;
  std::uint64_t ignitions_ = 0;
  std::uint64_t burnouts_ = 0;
  std::uint64_t extinguishments_ = 0;
};

} // namespace nd
