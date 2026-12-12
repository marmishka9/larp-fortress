#pragma once

// ---------------------------------------------------------------------------
// src/world/fire/fire_system.hpp — огонь, дым и тепло на тайлах (M9-FIRE-01).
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
// Память: индекс «тайл -> ячейка» — плотный массив int32 по размеру сетки
// (4 байта на тайл: 50 МБ для 256x256x192). Ячейки — компактный вектор,
// который растёт только под активные тайлы. После прогрева шаг не аллоцирует.
//
// Сборка: cmake --build build/tasks/M9-FIRE-01 --target world_fire
// Тесты:  ctest --test-dir build/tasks/M9-FIRE-01 -R world_fire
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
  bool hazard_reported = false; // событие BurnHazard уже отправлено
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

  // Сбрасывает активное множество, индекс, события и статистику. Настройки
  // (options, материалы, реестр, seed) сохраняются — это «новый мир».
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

  void step_once(World& world, float dt_seconds);
  void ensure_grid(const World& world);

  bool in_grid(Vec3i p) const noexcept;
  std::size_t linear(Vec3i p) const noexcept;

  bool liquid_extinguishes(const Tile& tile) const noexcept;
  bool add_smoke(Tile& tile, std::uint8_t amount) const noexcept;
  bool conduct(Tile& tile, std::uint16_t source_dk) const noexcept;
  void raise_temperature(Tile& tile, float delta_dk) const noexcept;

  void extinguish(World& world, std::size_t cell_index, Tile& tile);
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

  std::vector<MaterialEntry> by_material_;

  // Активное множество и плотный индекс. index_[linear(p)] == cell index + 1,
  // 0 = тайл не горит.
  std::vector<FireCell> cells_;
  std::vector<std::int32_t> index_;
  Vec3i size_{};

  std::vector<FireEvent> events_;
  std::uint32_t dropped_events_ = 0;

  float accumulator_ = 0.0f;
  std::uint64_t ticks_ = 0;
  std::uint64_t ignitions_ = 0;
  std::uint64_t burnouts_ = 0;
  std::uint64_t extinguishments_ = 0;
};

} // namespace nd
