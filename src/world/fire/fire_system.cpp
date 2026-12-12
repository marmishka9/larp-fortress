// ---------------------------------------------------------------------------
// src/world/fire/fire_system.cpp — шаг автомата огня/дыма/тепла (M9-FIRE-01).
//
// Зона: src/world/fire/** (AGENTS.md §2). См. fire_system.hpp — модель.
//
// Реализация без аллокаций в шаге: ячейки живут в одном векторе, индекс
// «тайл -> ячейка» — плотный массив по сетке, соседи читаются напрямую через
// World::at. Удаление ячеек — swap-remove в конце шага, поэтому ссылки внутри
// шага не держим (только индексы и локальные копии значений).
// ---------------------------------------------------------------------------

#include "fire_system.hpp"

#include <cstddef>

namespace nd {

namespace {

// 6-соседство: тепло и огонь ходят по осям, диагонали не соединяются.
constexpr int kNeighborOffsets[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                        {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};

// Вода остужает тайл на 150 °C (1500 dk), но не ниже комнатной температуры.
constexpr float kWaterCoolingDk = 1500.0f;

// Материал «выгорел»: интенсивность падает линейно от 1.0 к 0.25, ниже не
// опускается — тлеющий тайл всё ещё греет и дымит.
constexpr float kMinIntensity = 0.25f;

// Дефолты, выводимые из MaterialDef (у материала в контракте нет
// flammability — берём умеренную долю; content переопределяет set_material()).
constexpr float kDefFlammability = 0.5f;
constexpr float kDefFuel = 60.0f;
constexpr float kDefBurnRate = 6.0f;
constexpr float kDefHeatDkPerS = 500.0f;

// Принудительное воспламенение (факел, магма) негорючего тайла.
constexpr float kForcedFuel = 10.0f;
constexpr float kForcedBurnRate = 2.0f;
constexpr float kForcedHeatDkPerS = 500.0f;

float clampf(float value, float lo, float hi) noexcept {
  return value < lo ? lo : (value > hi ? hi : value);
}

std::uint16_t round_dk(float value) noexcept {
  return static_cast<std::uint16_t>(value + 0.5f);
}

} // namespace

// ---------------------------------------------------------------------------
// Настройка
// ---------------------------------------------------------------------------

void FireSystem::set_registry(const Registry& registry) {
  registry_ = registry;
  has_registry_ = true;
  // Выведенные из дефов записи перечитываем; явные (set_material) не трогаем.
  for (MaterialEntry& entry : by_material_) {
    if (!entry.explicit_set) {
      entry.resolved = false;
    }
  }
}

void FireSystem::set_material(DefId material, const MaterialFireProps& props) {
  if (material == kInvalidDef) {
    return;
  }
  if (material >= by_material_.size()) {
    by_material_.resize(static_cast<std::size_t>(material) + 1);
  }
  MaterialEntry& entry = by_material_[material];
  entry.props = props;
  entry.ignition_dk = props.ignition_k > 0.0f ? kelvin_to_dk(props.ignition_k) : 0;
  entry.resolved = true;
  entry.explicit_set = true;
}

const MaterialFireProps* FireSystem::material(DefId material) {
  if (material == kInvalidDef) {
    return nullptr;
  }
  (void)entry_for(material);
  // entry_for() мог вырастить by_material_ — индексируем заново.
  return &by_material_[material].props;
}

FireSystem::MaterialEntry FireSystem::entry_for(DefId material) {
  if (material == kInvalidDef) {
    return MaterialEntry{};
  }
  if (material >= by_material_.size()) {
    by_material_.resize(static_cast<std::size_t>(material) + 1);
  }
  MaterialEntry& entry = by_material_[material];
  if (entry.resolved) {
    return entry;
  }

  // Первое обращение: либо выводим из MaterialDef, либо фиксируем «не горит».
  entry.resolved = true;
  entry.ignition_dk = 0;
  entry.props = MaterialFireProps{};

  const MaterialDef* def = has_registry_ ? registry_.material(material) : nullptr;
  if (def != nullptr && def->ignition_k > 0.0f) {
    entry.props.ignition_k = def->ignition_k;
    entry.props.fuel = kDefFuel;
    entry.props.burn_rate = kDefBurnRate;
    entry.props.heat_dk_per_s = kDefHeatDkPerS;
    entry.props.flammability = kDefFlammability;
    entry.ignition_dk = kelvin_to_dk(static_cast<double>(def->ignition_k));
  }
  return entry;
}

// ---------------------------------------------------------------------------
// Запуск
// ---------------------------------------------------------------------------

bool FireSystem::ignite(World& world, Vec3i pos, bool force) {
  if (!world.in_bounds(pos)) {
    return false;
  }
  ensure_grid(world);
  if (index_[linear(pos)] != 0) {
    return false;
  }

  Tile& tile = world.at(pos);
  MaterialEntry entry = entry_for(static_cast<DefId>(tile.material));
  if (!entry.flammable()) {
    if (!force) {
      return false;
    }
    MaterialFireProps props;
    props.fuel = kForcedFuel;
    props.burn_rate = kForcedBurnRate;
    props.heat_dk_per_s = kForcedHeatDkPerS;
    entry.props = props;
    entry.ignition_dk = 0;
    entry.resolved = true;
  }
  return ignite_cell(world, pos, entry, tile.temperature_dk);
}

void FireSystem::update(World& world, float dt_seconds) {
  // NaN-safe: любое неположительное или NaN dt просто игнорируется.
  if (!(dt_seconds > 0.0f)) {
    return;
  }
  const float step_seconds =
      options_.tick_seconds > 0.0f ? options_.tick_seconds : kFireTickSeconds;
  accumulator_ += dt_seconds;

  int steps = 0;
  // Допуск гасит накопленную float-ошибку (0.1f + 0.2f + ...), чтобы шаг не
  // съедался округлением.
  while (accumulator_ + 1e-5f >= step_seconds) {
    step_once(world, step_seconds);
    accumulator_ -= step_seconds;
    if (++steps >= kFireMaxStepsPerUpdate) {
      accumulator_ = 0.0f; // догонять паузу бесконечными шагами нельзя
      break;
    }
  }
}

void FireSystem::tick(World& world) {
  const float step_seconds =
      options_.tick_seconds > 0.0f ? options_.tick_seconds : kFireTickSeconds;
  step_once(world, step_seconds);
}

void FireSystem::step_once(World& world, float dt_seconds) {
  ensure_grid(world);
  ++ticks_;
  if (cells_.empty()) {
    return;
  }

  // Новые ячейки (воспламенение соседей) обрабатываются со следующего шага:
  // снимок размера отделяет «уже горящие» от «только что зажжённых».
  const std::size_t snapshot = cells_.size();
  for (std::size_t i = 0; i < snapshot; ++i) {
    if (!cells_[i].alive) {
      continue;
    }
    const Vec3i pos = cells_[i].pos;
    Tile& tile = world.at(pos);

    // Вода тушит первой: мокрый тайл не горит и не копит тепло.
    if (liquid_extinguishes(tile)) {
      extinguish(world, i, tile);
      continue;
    }

    const float intensity = cells_[i].intensity;

    // Топливо убывает пропорционально интенсивности и скорости горения.
    const float fuel = cells_[i].fuel - cells_[i].burn_rate * intensity * dt_seconds;
    if (fuel <= 0.0f) {
      cells_[i].fuel = 0.0f;
      burnout(world, i, tile);
      continue;
    }
    const float fuel_max = cells_[i].fuel_max > 0.0f ? cells_[i].fuel_max : 1.0f;
    cells_[i].fuel = fuel;
    cells_[i].intensity =
        kMinIntensity + (1.0f - kMinIntensity) * clampf(fuel / fuel_max, 0.0f, 1.0f);

    // Тепло в самом тайле и дым. Параметры взяты при воспламенении (ячейка),
    // поэтому смена таблицы материалов не «перезапускает» пожар.
    raise_temperature(tile, cells_[i].heat_dk_per_s * cells_[i].intensity * dt_seconds);
    if (add_smoke(tile, options_.smoke_per_tick)) {
      world.mark_dirty(pos);
    }

    // Ожог — один раз за жизнь ячейки.
    if (tile.temperature_dk >= options_.burn_hazard_dk && !cells_[i].hazard_reported) {
      cells_[i].hazard_reported = true;
      push_event(FireEvent{pos, FireEventKind::BurnHazard, tile.temperature_dk, cells_[i].fuel});
    }
    world.mark_dirty(pos);

    // Соседи: дым, тепло, воспламенение.
    const std::uint16_t source_dk = tile.temperature_dk;
    for (const auto& offset : kNeighborOffsets) {
      const int nx = static_cast<int>(pos.x) + offset[0];
      const int ny = static_cast<int>(pos.y) + offset[1];
      const int nz = static_cast<int>(pos.z) + offset[2];
      if (nx < 0 || ny < 0 || nz < 0 || nx >= size_.x || ny >= size_.y || nz >= size_.z) {
        continue;
      }
      const Vec3i next{static_cast<std::int16_t>(nx), static_cast<std::int16_t>(ny),
                       static_cast<std::int16_t>(nz)};
      const std::size_t neighbour_slot = linear(next);
      // Горящий сосед уже имеет собственный источник тепла и дыма: не тратим
      // на него ни чтение тайла, ни теплопередачу (иначе O(6 * активных) на
      // плотном пожаре читает одни и те же тайлы дважды за шаг).
      if (index_[neighbour_slot] != 0) {
        continue;
      }
      Tile& neighbour = world.at(next);

      bool changed = add_smoke(neighbour, options_.smoke_spread);
      if (conduct(neighbour, source_dk)) {
        changed = true;
      }
      if (changed) {
        world.mark_dirty(next);
      }

      const MaterialEntry next_entry = entry_for(static_cast<DefId>(neighbour.material));
      if (!next_entry.flammable() || neighbour.temperature_dk < next_entry.ignition_dk) {
        continue;
      }
      const float chance = next_entry.props.flammability * options_.spread_chance;
      if (!(chance > 0.0f)) {
        continue;
      }
      if (chance < 1.0f && rng_.next_float() >= chance) {
        continue;
      }
      ignite_cell(world, next, next_entry, neighbour.temperature_dk);
    }
  }

  compact();
}

// ---------------------------------------------------------------------------
// Состояние
// ---------------------------------------------------------------------------

bool FireSystem::burning(Vec3i pos) const noexcept {
  if (index_.empty() || !in_grid(pos)) {
    return false;
  }
  return index_[linear(pos)] != 0;
}

float FireSystem::fuel_at(Vec3i pos) const noexcept {
  if (index_.empty() || !in_grid(pos)) {
    return -1.0f;
  }
  const std::int32_t slot = index_[linear(pos)];
  if (slot == 0) {
    return -1.0f;
  }
  return cells_[static_cast<std::size_t>(slot - 1)].fuel;
}

float FireSystem::intensity_at(Vec3i pos) const noexcept {
  if (index_.empty() || !in_grid(pos)) {
    return -1.0f;
  }
  const std::int32_t slot = index_[linear(pos)];
  if (slot == 0) {
    return -1.0f;
  }
  return cells_[static_cast<std::size_t>(slot - 1)].intensity;
}

void FireSystem::reset() {
  cells_.clear();
  index_.clear();
  size_ = {};
  events_.clear();
  dropped_events_ = 0;
  accumulator_ = 0.0f;
  ticks_ = 0;
  ignitions_ = 0;
  burnouts_ = 0;
  extinguishments_ = 0;
}

// ---------------------------------------------------------------------------
// Внутренние шаги
// ---------------------------------------------------------------------------

void FireSystem::ensure_grid(const World& world) {
  if (size_.x == world.size.x && size_.y == world.size.y && size_.z == world.size.z) {
    return;
  }
  size_ = world.size;
  cells_.clear();
  std::size_t count = 0;
  if (size_.x > 0 && size_.y > 0 && size_.z > 0) {
    count = static_cast<std::size_t>(size_.x) * static_cast<std::size_t>(size_.y) *
            static_cast<std::size_t>(size_.z);
  }
  index_.assign(count, 0);
}

bool FireSystem::in_grid(Vec3i p) const noexcept {
  return p.x >= 0 && p.y >= 0 && p.z >= 0 && p.x < size_.x && p.y < size_.y && p.z < size_.z;
}

std::size_t FireSystem::linear(Vec3i p) const noexcept {
  return (static_cast<std::size_t>(p.z) * static_cast<std::size_t>(size_.y) +
          static_cast<std::size_t>(p.y)) *
             static_cast<std::size_t>(size_.x) +
         static_cast<std::size_t>(p.x);
}

bool FireSystem::liquid_extinguishes(const Tile& tile) const noexcept {
  if (tile.liquid == 0 || tile.liquid_level < options_.extinguish_liquid_level) {
    return false;
  }
  return water_fluid_ == kInvalidDef || static_cast<DefId>(tile.liquid) == water_fluid_;
}

bool FireSystem::add_smoke(Tile& tile, std::uint8_t amount) const noexcept {
  // Tile::gas — uint8; DefId > 255 не помещается, значит дым выключен.
  if (smoke_gas_ == kInvalidDef || smoke_gas_ > 0xFF || amount == 0) {
    return false;
  }
  const auto smoke = static_cast<std::uint8_t>(smoke_gas_);
  // Чужой газ не перезаписываем: смешением газов владеет gas-модуль.
  if (tile.gas != 0 && tile.gas != smoke) {
    return false;
  }
  const int raised = static_cast<int>(tile.gas_conc) + static_cast<int>(amount);
  const auto capped = static_cast<std::uint8_t>(raised > 255 ? 255 : raised);
  if (tile.gas == smoke && tile.gas_conc == capped) {
    return false;
  }
  tile.gas = smoke;
  tile.gas_conc = capped;
  return true;
}

bool FireSystem::conduct(Tile& tile, std::uint16_t source_dk) const noexcept {
  const std::uint16_t current =
      tile.temperature_dk == kInvalidTemperatureDk ? kRoomTemperatureDk : tile.temperature_dk;
  const float delta =
      (static_cast<float>(source_dk) - static_cast<float>(current)) * options_.conduction;
  if (delta < 1.0f) {
    return false;
  }
  const float heated =
      clampf(static_cast<float>(current) + delta, static_cast<float>(kRoomTemperatureDk),
             static_cast<float>(kMaxTemperatureDk));
  const auto value = round_dk(heated);
  if (value == tile.temperature_dk) {
    return false;
  }
  tile.temperature_dk = value;
  return true;
}

void FireSystem::raise_temperature(Tile& tile, float delta_dk) const noexcept {
  const std::uint16_t current =
      tile.temperature_dk == kInvalidTemperatureDk ? kRoomTemperatureDk : tile.temperature_dk;
  const float heated =
      clampf(static_cast<float>(current) + delta_dk, static_cast<float>(kRoomTemperatureDk),
             static_cast<float>(kMaxTemperatureDk));
  tile.temperature_dk = round_dk(heated);
}

void FireSystem::extinguish(World& world, std::size_t cell_index, Tile& tile) {
  const Vec3i pos = cells_[cell_index].pos;
  cells_[cell_index].alive = false;

  // Вода испаряется: одна единица уровня за тушение.
  if (tile.liquid_level > 0) {
    --tile.liquid_level;
  }
  // Тушение остужает тайл.
  const std::uint16_t current =
      tile.temperature_dk == kInvalidTemperatureDk ? kRoomTemperatureDk : tile.temperature_dk;
  float cooled = static_cast<float>(current) - kWaterCoolingDk;
  if (cooled < static_cast<float>(kRoomTemperatureDk)) {
    cooled = static_cast<float>(kRoomTemperatureDk);
  }
  tile.temperature_dk = round_dk(cooled);

  world.mark_dirty(pos);
  ++extinguishments_;
  push_event(FireEvent{pos, FireEventKind::Extinguished, tile.temperature_dk, 0.0f});
}

void FireSystem::burnout(World& world, std::size_t cell_index, Tile& tile) {
  const Vec3i pos = cells_[cell_index].pos;
  cells_[cell_index].alive = false;
  ++burnouts_;

  const bool structural = tile.material != 0;
  if (options_.consume_on_burnout) {
    tile.material = 0;
    tile.type = 0;
    world.mark_dirty(pos);
  }
  push_event(FireEvent{pos, FireEventKind::BurnedOut, tile.temperature_dk, 0.0f});
  if (structural && options_.collapse_on_burnout) {
    push_event(FireEvent{pos, FireEventKind::Collapsed, tile.temperature_dk, 0.0f});
  }
}

bool FireSystem::ignite_cell(World& world, Vec3i pos, const MaterialEntry& entry,
                             std::uint16_t temperature_dk) {
  const std::size_t slot = linear(pos);
  if (index_[slot] != 0) {
    return false;
  }

  FireCell cell;
  cell.pos = pos;
  cell.fuel = entry.props.fuel > 0.0f ? entry.props.fuel : kForcedFuel;
  cell.fuel_max = cell.fuel;
  cell.intensity = 1.0f;
  cell.burn_rate = entry.props.burn_rate;
  cell.heat_dk_per_s = entry.props.heat_dk_per_s;
  cells_.push_back(cell);
  index_[slot] = static_cast<std::int32_t>(cells_.size());
  ++ignitions_;

  world.mark_dirty(pos);
  push_event(FireEvent{pos, FireEventKind::Ignited, temperature_dk, cell.fuel});
  return true;
}

void FireSystem::compact() {
  // Swap-remove в обратном порядке: всё, что выше i, уже живо и не двигается
  // повторно; cell_index в index_ правится в remove_cell().
  for (std::size_t i = cells_.size(); i-- > 0;) {
    if (!cells_[i].alive) {
      remove_cell(i);
    }
  }
}

void FireSystem::remove_cell(std::size_t cell_index) {
  index_[linear(cells_[cell_index].pos)] = 0;
  if (cell_index + 1 != cells_.size()) {
    cells_[cell_index] = cells_.back();
    index_[linear(cells_[cell_index].pos)] = static_cast<std::int32_t>(cell_index + 1);
  }
  cells_.pop_back();
}

void FireSystem::push_event(const FireEvent& event) {
  if (events_.size() >= kFireMaxQueuedEvents) {
    ++dropped_events_;
    return;
  }
  events_.push_back(event);
}

} // namespace nd
