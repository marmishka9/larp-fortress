// ---------------------------------------------------------------------------
// src/world/gas/gas_system.cpp — шаг автомата газа, вентиляции и утечек
// (M9-GAS-02).
//
// Зона: src/world/gas/** (AGENTS.md §2). См. gas_system.hpp — модель.
//
// Реализация без аллокаций в шаге: ячейки живут в одном векторе, индекс
// «тайл -> ячейка» — плотный массив по сетке, соседи читаются напрямую через
// World::at. Удаление ячеек — swap-remove в конце шага, поэтому ссылки внутри
// шага не держим (только индексы и локальные копии значений).
//
// Масса: каждая ячейка держит кэш суммы (`total`), изменение концентрации идёт
// только через add_units/take_units, а все внешние притоки/стоки учитываются в
// injected_units_/extracted_units_/discarded_units_. Так `mass_error()` равен
// нулю без повторного сканирования всех слотов.
// ---------------------------------------------------------------------------

#include "gas_system.hpp"

#include <algorithm>
#include <cstddef>

namespace nd {

namespace {

// 6-соседство: газ ходит по осям, диагонали не соединяются.
constexpr int kNeighborOffsets[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                        {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};

float clampf(float value, float lo, float hi) noexcept {
  return value < lo ? lo : (value > hi ? hi : value);
}

std::uint8_t bit_of(int slot) noexcept {
  return static_cast<std::uint8_t>(1u << slot);
}

// Индекс младшего установленного бита. Маска — uint8, поэтому цикл короткий;
// так шаг обходит только присутствующие газы, а не все 8 слотов.
int lowest_bit(std::uint8_t bits) noexcept {
  int slot = 0;
  while ((bits & 1u) == 0) {
    bits = static_cast<std::uint8_t>(bits >> 1);
    ++slot;
  }
  return slot;
}

} // namespace

// ---------------------------------------------------------------------------
// Свойства газов и слоты
// ---------------------------------------------------------------------------

void GasSystem::set_registry(const Registry& registry) {
  registry_ = registry;
  has_registry_ = true;
  // Выведенные из дефов записи перечитываем; явные (set_gas) не трогаем.
  for (GasEntry& entry : slot_entries_) {
    resolve_entry(entry);
  }
}

bool GasSystem::set_gas(DefId gas, const GasProps& props) {
  const int slot = ensure_slot(gas);
  if (slot < 0) {
    return false;
  }
  GasEntry& entry = slot_entries_[static_cast<std::size_t>(slot)];
  entry.props = props;
  entry.explicit_set = true;
  entry.ignition_dk =
      props.ignition_k > 0.0f ? kelvin_to_dk(static_cast<double>(props.ignition_k)) : 0;
  return true;
}

const GasProps* GasSystem::gas_props(DefId gas) {
  const int slot = ensure_slot(gas);
  if (slot < 0) {
    return nullptr;
  }
  // ensure_slot() мог вырастить slot_entries_ — индексируем заново.
  return &slot_entries_[static_cast<std::size_t>(slot)].props;
}

bool GasSystem::has_gas(DefId gas) const noexcept {
  return slot_of(gas) >= 0;
}

void GasSystem::resolve_entry(GasEntry& entry) {
  if (!entry.explicit_set) {
    // Первое обращение: либо выводим из GasDef, либо оставляем дефолты —
    // «инертный газ без особенностей».
    GasProps props;
    const GasDef* def = has_registry_ ? registry_.gas(entry.def) : nullptr;
    if (def != nullptr) {
      props.ignition_k = def->ignition_k;
      props.explosive = def->ignition_k > 0.0f;
      props.toxic = def->toxicity > 0.0f;
      props.asphyxiant = def->asphyxiant;
    }
    entry.props = props;
  }
  entry.ignition_dk =
      entry.props.ignition_k > 0.0f ? kelvin_to_dk(static_cast<double>(entry.props.ignition_k)) : 0;
}

int GasSystem::ensure_slot(DefId gas) {
  if (gas == kInvalidDef) {
    return -1;
  }
  if (static_cast<std::size_t>(gas) >= slot_of_def_.size()) {
    slot_of_def_.resize(static_cast<std::size_t>(gas) + 1, -1);
  }
  const int existing = slot_of_def_[static_cast<std::size_t>(gas)];
  if (existing >= 0) {
    return existing;
  }
  if (slot_entries_.size() >= static_cast<std::size_t>(kGasMaxTypes)) {
    return -1;
  }
  GasEntry entry;
  entry.def = gas;
  resolve_entry(entry);
  const int slot = static_cast<int>(slot_entries_.size());
  slot_entries_.push_back(entry);
  slot_of_def_[static_cast<std::size_t>(gas)] = static_cast<std::int16_t>(slot);
  return slot;
}

int GasSystem::slot_of(DefId gas) const noexcept {
  if (gas == kInvalidDef || static_cast<std::size_t>(gas) >= slot_of_def_.size()) {
    return -1;
  }
  return slot_of_def_[static_cast<std::size_t>(gas)];
}

// ---------------------------------------------------------------------------
// Источники и вентиляция
// ---------------------------------------------------------------------------

bool GasSystem::add_source(Vec3i pos, DefId gas, std::uint8_t rate, std::uint32_t ticks) {
  if (gas == kInvalidDef || rate == 0) {
    return false;
  }
  if (ensure_slot(gas) < 0) {
    return false;
  }
  GasSource source;
  source.pos = pos;
  source.gas = gas;
  source.rate = rate;
  source.ticks_left = ticks;
  sources_.push_back(source);
  return true;
}

std::size_t GasSystem::clear_sources(Vec3i pos) {
  std::size_t removed = 0;
  for (std::size_t i = 0; i < sources_.size(); ++i) {
    GasSource& source = sources_[i];
    if (source.alive && source.pos.x == pos.x && source.pos.y == pos.y && source.pos.z == pos.z) {
      source.alive = false;
      ++removed;
    }
  }
  if (removed > 0) {
    compact_actors();
  }
  return removed;
}

bool GasSystem::set_vent(Vec3i pos, std::uint8_t extract) {
  for (std::size_t i = 0; i < vents_.size(); ++i) {
    GasVent& vent = vents_[i];
    if (vent.pos.x == pos.x && vent.pos.y == pos.y && vent.pos.z == pos.z) {
      if (extract == 0) {
        vent.alive = false;
        compact_actors();
      } else {
        vent.extract = extract;
      }
      return true;
    }
  }
  if (extract == 0) {
    return false;
  }
  GasVent vent;
  vent.pos = pos;
  vent.extract = extract;
  vents_.push_back(vent);
  return true;
}

bool GasSystem::clear_vent(Vec3i pos) {
  for (std::size_t i = 0; i < vents_.size(); ++i) {
    GasVent& vent = vents_[i];
    if (vent.pos.x == pos.x && vent.pos.y == pos.y && vent.pos.z == pos.z) {
      vent.alive = false;
      compact_actors();
      return true;
    }
  }
  return false;
}

std::uint8_t GasSystem::vent_rate(Vec3i pos) const {
  for (const GasVent& vent : vents_) {
    if (vent.alive && vent.pos.x == pos.x && vent.pos.y == pos.y && vent.pos.z == pos.z) {
      return vent.extract;
    }
  }
  return 0;
}

// ---------------------------------------------------------------------------
// Утечки
// ---------------------------------------------------------------------------

bool GasSystem::add_leak(Vec3i pos, DefId gas, std::uint8_t rate, std::uint32_t ticks) {
  if (gas == kInvalidDef || rate == 0) {
    return false;
  }
  if (ensure_slot(gas) < 0) {
    return false;
  }
  GasLeak leak;
  leak.pos = pos;
  leak.gas = gas;
  leak.rate = rate;
  leak.ticks_left = ticks;
  leaks_.push_back(leak);
  return true;
}

std::size_t GasSystem::clear_leaks(Vec3i pos) {
  std::size_t removed = 0;
  for (std::size_t i = 0; i < leaks_.size(); ++i) {
    GasLeak& leak = leaks_[i];
    if (leak.alive && leak.pos.x == pos.x && leak.pos.y == pos.y && leak.pos.z == pos.z) {
      leak.alive = false;
      ++removed;
    }
  }
  if (removed > 0) {
    compact_actors();
  }
  return removed;
}

// ---------------------------------------------------------------------------
// Запуск
// ---------------------------------------------------------------------------

bool GasSystem::emit(World& world, Vec3i pos, DefId gas, std::uint8_t amount) {
  if (amount == 0 || !world.in_bounds(pos)) {
    return false;
  }
  ensure_grid(world);
  if (blocking(world.at(pos))) {
    return false;
  }
  const int slot = ensure_slot(gas);
  if (slot < 0) {
    return false;
  }
  const std::size_t index = ensure_cell(pos);
  const int room = static_cast<int>(options_.max_total_conc) - total_of(cells_[index]);
  if (room <= 0) {
    return false;
  }
  const int add = static_cast<int>(amount) < room ? static_cast<int>(amount) : room;
  add_units(cells_[index], slot, add);
  emitted_units_ += static_cast<std::uint64_t>(add);
  injected_units_ += static_cast<std::uint64_t>(add);
  world.mark_dirty(pos);
  return true;
}

void GasSystem::update(World& world, float dt_seconds) {
  // NaN-safe: любое неположительное или NaN dt просто игнорируется.
  if (!(dt_seconds > 0.0f)) {
    return;
  }
  const float step_seconds = options_.tick_seconds > 0.0f ? options_.tick_seconds : kGasTickSeconds;
  accumulator_ += dt_seconds;

  int steps = 0;
  // Допуск гасит накопленную float-ошибку (0.1f + 0.2f + ...), чтобы шаг не
  // съедался округлением.
  while (accumulator_ + 1e-5f >= step_seconds) {
    step_once(world);
    accumulator_ -= step_seconds;
    if (++steps >= kGasMaxStepsPerUpdate) {
      accumulator_ = 0.0f; // догонять паузу бесконечными шагами нельзя
      break;
    }
  }
}

void GasSystem::tick(World& world) {
  step_once(world);
}

void GasSystem::step_once(World& world) {
  ensure_grid(world);
  ++ticks_;

  // Доля переноса на соседа: diffusion * 0.5 — при diffusion = 1 соседи
  // выравниваются за один шаг, а не «переливаются» друг через друга.
  const float scale = options_.diffusion_scale > 0.0f ? options_.diffusion_scale : 0.0f;
  for (std::size_t slot = 0; slot < slot_entries_.size(); ++slot) {
    const float diffusion = clampf(slot_entries_[slot].props.diffusion, 0.0f, 1.0f);
    slot_scale_[slot] = diffusion * 0.5f * scale;
  }

  apply_sources(world);
  apply_leaks(world);
  apply_vents(world);
  diffuse(world);
  detect_hazards(world);
  sync_tiles(world);
  compact();
}

// ---------------------------------------------------------------------------
// Состояние
// ---------------------------------------------------------------------------

bool GasSystem::is_active(Vec3i pos) const noexcept {
  return cell_index(pos) != 0;
}

std::uint8_t GasSystem::concentration(Vec3i pos, DefId gas) const noexcept {
  const std::int32_t index = cell_index(pos);
  const int slot = slot_of(gas);
  if (index == 0 || slot < 0) {
    return 0;
  }
  return cells_[static_cast<std::size_t>(index - 1)].conc[static_cast<std::size_t>(slot)];
}

std::uint32_t GasSystem::total_concentration(Vec3i pos) const noexcept {
  const std::int32_t index = cell_index(pos);
  if (index == 0) {
    return 0;
  }
  return static_cast<std::uint32_t>(total_of(cells_[static_cast<std::size_t>(index - 1)]));
}

std::uint64_t GasSystem::total_concentration() const noexcept {
  std::uint64_t total = 0;
  for (const GasCell& cell : cells_) {
    total += static_cast<std::uint64_t>(total_of(cell));
  }
  return total;
}

std::int64_t GasSystem::mass_error() const noexcept {
  const std::int64_t injected = static_cast<std::int64_t>(injected_units_);
  const std::int64_t extracted = static_cast<std::int64_t>(extracted_units_);
  const std::int64_t discarded = static_cast<std::int64_t>(discarded_units_);
  const std::int64_t present = static_cast<std::int64_t>(total_concentration());
  return injected - extracted - discarded - present;
}

void GasSystem::reset() {
  sources_.clear();
  vents_.clear();
  leaks_.clear();
  cells_.clear();
  index_.clear();
  size_ = {};
  events_.clear();
  dropped_events_ = 0;
  accumulator_ = 0.0f;
  ticks_ = 0;
  emitted_units_ = 0;
  extracted_units_ = 0;
  injected_units_ = 0;
  leaked_units_ = 0;
  discarded_units_ = 0;
}

// ---------------------------------------------------------------------------
// Внутренние шаги
// ---------------------------------------------------------------------------

void GasSystem::ensure_grid(const World& world) {
  if (size_.x == world.size.x && size_.y == world.size.y && size_.z == world.size.z) {
    return;
  }
  // Старый мир исчезает вместе с газом: списываем его в discarded, иначе
  // mass_error() покажет «пропажу» после смены размера.
  discarded_units_ += total_concentration();
  size_ = world.size;
  cells_.clear();
  std::size_t count = 0;
  if (size_.x > 0 && size_.y > 0 && size_.z > 0) {
    count = static_cast<std::size_t>(size_.x) * static_cast<std::size_t>(size_.y) *
            static_cast<std::size_t>(size_.z);
  }
  index_.assign(count, 0);
}

bool GasSystem::in_grid(Vec3i p) const noexcept {
  return p.x >= 0 && p.y >= 0 && p.z >= 0 && p.x < size_.x && p.y < size_.y && p.z < size_.z;
}

std::size_t GasSystem::linear(Vec3i p) const noexcept {
  return (static_cast<std::size_t>(p.z) * static_cast<std::size_t>(size_.y) +
          static_cast<std::size_t>(p.y)) *
             static_cast<std::size_t>(size_.x) +
         static_cast<std::size_t>(p.x);
}

std::int32_t GasSystem::cell_index(Vec3i p) const noexcept {
  if (index_.empty() || !in_grid(p)) {
    return 0;
  }
  const std::size_t slot = linear(p);
  if (slot >= index_.size()) {
    return 0;
  }
  return index_[slot];
}

std::size_t GasSystem::ensure_cell(Vec3i pos) {
  const std::size_t slot = linear(pos);
  if (index_[slot] != 0) {
    return static_cast<std::size_t>(index_[slot] - 1);
  }
  GasCell cell;
  cell.pos = pos;
  cells_.push_back(cell);
  index_[slot] = static_cast<std::int32_t>(cells_.size());
  return cells_.size() - 1;
}

void GasSystem::apply_sources(World& world) {
  if (sources_.empty()) {
    return;
  }
  const int max_total = static_cast<int>(options_.max_total_conc);
  for (GasSource& source : sources_) {
    if (!source.alive || !in_grid(source.pos) || blocking(world.at(source.pos))) {
      continue;
    }
    const int slot = slot_of(source.gas);
    if (slot < 0) {
      continue;
    }
    const std::size_t index = ensure_cell(source.pos);
    const int room = max_total - total_of(cells_[index]);
    if (room > 0) {
      const int add = static_cast<int>(source.rate) < room ? static_cast<int>(source.rate) : room;
      add_units(cells_[index], slot, add);
      injected_units_ += static_cast<std::uint64_t>(add);
      world.mark_dirty(source.pos);
    }
    if (source.ticks_left > 0) {
      --source.ticks_left;
      if (source.ticks_left == 0) {
        source.alive = false;
      }
    }
  }
  compact_actors();
}

void GasSystem::apply_vents(World& world) {
  for (GasVent& vent : vents_) {
    if (!vent.alive || !in_grid(vent.pos)) {
      continue;
    }
    const std::int32_t index = cell_index(vent.pos);
    if (index == 0) {
      continue;
    }
    GasCell& cell = cells_[static_cast<std::size_t>(index - 1)];
    int remaining = static_cast<int>(vent.extract);
    int taken = 0;
    std::uint8_t bits = cell.mask;
    while (bits != 0 && remaining > 0) {
      const int slot = lowest_bit(bits);
      bits = static_cast<std::uint8_t>(bits & static_cast<std::uint8_t>(bits - 1u));
      const int have = cell.conc[static_cast<std::size_t>(slot)];
      const int take = have < remaining ? have : remaining;
      take_units(cell, slot, take);
      remaining -= take;
      taken += take;
    }
    if (taken > 0) {
      extracted_units_ += static_cast<std::uint64_t>(taken);
      world.mark_dirty(vent.pos);
    }
  }
}

void GasSystem::apply_leaks(World& world) {
  if (leaks_.empty()) {
    return;
  }
  const int max_total = static_cast<int>(options_.max_total_conc);
  const World& cworld = world;
  for (GasLeak& leak : leaks_) {
    if (!leak.alive) {
      continue;
    }
    if (leak.ticks_left > 0) {
      --leak.ticks_left;
      if (leak.ticks_left == 0) {
        leak.alive = false;
      }
    }
    if (max_total <= 0 || !in_grid(leak.pos)) {
      continue;
    }
    const int slot = slot_of(leak.gas);
    if (slot < 0) {
      continue;
    }

    // Приёмники утечки: сам тайл (если проходим) и 6 проходимых соседей.
    Vec3i receivers[7];
    int count = 0;
    if (!blocking(cworld.at(leak.pos))) {
      receivers[count++] = leak.pos;
    }
    for (const auto& offset : kNeighborOffsets) {
      const int nx = static_cast<int>(leak.pos.x) + offset[0];
      const int ny = static_cast<int>(leak.pos.y) + offset[1];
      const int nz = static_cast<int>(leak.pos.z) + offset[2];
      if (nx < 0 || ny < 0 || nz < 0 || nx >= size_.x || ny >= size_.y || nz >= size_.z) {
        continue;
      }
      const Vec3i next{static_cast<std::int16_t>(nx), static_cast<std::int16_t>(ny),
                       static_cast<std::int16_t>(nz)};
      if (!blocking(cworld.at(next))) {
        receivers[count++] = next;
      }
    }
    if (count == 0) {
      continue; // вокруг только стены: газу некуда идти
    }

    // Делим rate поровну; остаток получают первые приёмники. Порядок
    // фиксирован (сам тайл, затем 6-соседство), поэтому шаг детерминирован.
    const int rate = static_cast<int>(leak.rate);
    const int base = rate / count;
    int remainder = rate % count;
    for (int r = 0; r < count; ++r) {
      int units = base + (remainder > 0 ? 1 : 0);
      if (remainder > 0) {
        --remainder;
      }
      if (units <= 0) {
        continue;
      }
      const std::size_t index = ensure_cell(receivers[r]);
      const int room = max_total - total_of(cells_[index]);
      if (units > room) {
        units = room;
      }
      if (units <= 0) {
        continue;
      }
      add_units(cells_[index], slot, units);
      injected_units_ += static_cast<std::uint64_t>(units);
      leaked_units_ += static_cast<std::uint64_t>(units);
      world.mark_dirty(receivers[r]);
    }
  }
  compact_actors();
}

void GasSystem::diffuse(World& world) {
  if (cells_.empty()) {
    return;
  }
  const int max_total = static_cast<int>(options_.max_total_conc);
  if (max_total <= 0) {
    return;
  }
  const World& cworld = world;
  // Новые ячейки (газ пришёл соседу) обрабатываются со следующего шага:
  // снимок размера отделяет «уже активные» от «только что созданных».
  const std::size_t snapshot = cells_.size();
  for (std::size_t i = 0; i < snapshot; ++i) {
    if (cells_[i].mask == 0) {
      continue;
    }
    const Vec3i pos = cells_[i].pos;
    for (const auto& offset : kNeighborOffsets) {
      const int nx = static_cast<int>(pos.x) + offset[0];
      const int ny = static_cast<int>(pos.y) + offset[1];
      const int nz = static_cast<int>(pos.z) + offset[2];
      if (nx < 0 || ny < 0 || nz < 0 || nx >= size_.x || ny >= size_.y || nz >= size_.z) {
        continue;
      }
      const Vec3i next{static_cast<std::int16_t>(nx), static_cast<std::int16_t>(ny),
                       static_cast<std::int16_t>(nz)};
      const std::int32_t neighbour_index = index_[linear(next)];
      std::size_t target = 0;
      if (neighbour_index == 0) {
        // Стена газ не принимает. Пустой проходимый сосед активируется только
        // если есть чем поделиться — иначе не плодим пустые ячейки.
        if (blocking(cworld.at(next))) {
          continue;
        }
        bool can_move = false;
        std::uint8_t probe = cells_[i].mask;
        while (probe != 0) {
          const int slot = lowest_bit(probe);
          probe = static_cast<std::uint8_t>(probe & static_cast<std::uint8_t>(probe - 1u));
          if (cells_[i].conc[static_cast<std::size_t>(slot)] >= 2 &&
              slot_scale_[static_cast<std::size_t>(slot)] > 0.0f) {
            can_move = true;
            break;
          }
        }
        if (!can_move) {
          continue;
        }
        // ensure_cell() может вырастить cells_ и сдвинуть память: работаем
        // только по индексам, источник перечитываем после вызова.
        target = ensure_cell(next);
      } else {
        target = static_cast<std::size_t>(neighbour_index - 1);
      }

      std::uint8_t bits = cells_[i].mask;
      while (bits != 0) {
        const int slot = lowest_bit(bits);
        bits = static_cast<std::uint8_t>(bits & static_cast<std::uint8_t>(bits - 1u));
        const int source_conc = cells_[i].conc[static_cast<std::size_t>(slot)];
        if (source_conc < 2) {
          continue;
        }
        const int neighbour_conc = cells_[target].conc[static_cast<std::size_t>(slot)];
        const int diff = source_conc - neighbour_conc;
        // Разница в 1 единицу — «поровну» в пределах кванта хранения: не
        // гоняем газ туда-обратно.
        if (diff < 2) {
          continue;
        }
        const float scale = slot_scale_[static_cast<std::size_t>(slot)];
        if (!(scale > 0.0f)) {
          continue;
        }
        int transfer = static_cast<int>(static_cast<float>(diff) * scale + 0.5f);
        if (transfer <= 0) {
          transfer = 1; // газ обязан двигаться: застой на округлении не нужен
        }
        if (transfer > diff - 1) {
          transfer = diff - 1; // сосед остаётся ниже источника
        }
        const int room = max_total - total_of(cells_[target]);
        if (room <= 0) {
          continue;
        }
        if (transfer > room) {
          transfer = room;
        }
        const int source_now = cells_[i].conc[static_cast<std::size_t>(slot)];
        if (transfer > source_now) {
          transfer = source_now;
        }
        if (transfer <= 0) {
          continue;
        }
        take_units(cells_[i], slot, transfer);
        add_units(cells_[target], slot, transfer);
      }
    }
  }
}

void GasSystem::detect_hazards(World& world) {
  if (!options_.detect_hazards || cells_.empty()) {
    return;
  }
  for (GasCell& cell : cells_) {
    if (cell.mask == 0) {
      continue;
    }
    bool hazard = false;
    bool explosive = false;
    DefId hazard_gas = kInvalidDef;
    DefId explosive_gas = kInvalidDef;
    std::uint8_t hazard_conc = 0;
    std::uint8_t explosive_conc = 0;

    std::uint8_t bits = cell.mask;
    while (bits != 0) {
      const int slot = lowest_bit(bits);
      bits = static_cast<std::uint8_t>(bits & static_cast<std::uint8_t>(bits - 1u));
      const GasEntry& entry = slot_entries_[static_cast<std::size_t>(slot)];
      const std::uint8_t conc = cell.conc[static_cast<std::size_t>(slot)];
      if (conc == 0) {
        continue;
      }
      if (entry.props.toxic || entry.props.asphyxiant) {
        const std::uint8_t threshold =
            options_.hazard_conc != 0 ? options_.hazard_conc : entry.props.hazard_conc;
        if (threshold != 0 && conc >= threshold && conc > hazard_conc) {
          hazard = true;
          hazard_gas = entry.def;
          hazard_conc = conc;
        }
      }
      if (entry.ignition_dk != 0) {
        const std::uint8_t threshold =
            options_.explosive_conc != 0 ? options_.explosive_conc : entry.props.explosive_conc;
        if (threshold != 0 && conc >= threshold && conc > explosive_conc &&
            ignition_near(world, cell.pos, entry.ignition_dk)) {
          explosive = true;
          explosive_gas = entry.def;
          explosive_conc = conc;
        }
      }
    }

    if (hazard) {
      if (!cell.hazard_reported) {
        cell.hazard_reported = true;
        push_event(GasEvent{cell.pos, GasEventKind::Hazard, hazard_gas, hazard_conc});
      }
    } else {
      cell.hazard_reported = false;
    }
    if (explosive) {
      if (!cell.explosive_reported) {
        cell.explosive_reported = true;
        push_event(GasEvent{cell.pos, GasEventKind::Explosive, explosive_gas, explosive_conc});
      }
    } else {
      cell.explosive_reported = false;
    }
  }
}

void GasSystem::sync_tiles(World& world) {
  for (GasCell& cell : cells_) {
    if (cell.mask == 0) {
      cell.alive = false;
      // Тайл больше не содержит газа: стираем зеркало, иначе сейв/оверлей
      // покажет газ, которого в симуляции нет.
      Tile& empty = world.at(cell.pos);
      if (empty.gas != 0 || empty.gas_conc != 0) {
        empty.gas = 0;
        empty.gas_conc = 0;
        world.mark_dirty(cell.pos);
      }
      continue;
    }
    int dominant = -1;
    int dominant_conc = 0;
    std::uint8_t bits = cell.mask;
    while (bits != 0) {
      const int slot = lowest_bit(bits);
      bits = static_cast<std::uint8_t>(bits & static_cast<std::uint8_t>(bits - 1u));
      const int conc = cell.conc[static_cast<std::size_t>(slot)];
      if (conc > dominant_conc) {
        dominant = slot;
        dominant_conc = conc;
      }
    }
    Tile& tile = world.at(cell.pos);
    // Tile::gas — uint8: газ с DefId > 255 симулируется, но в тайл не пишется.
    const DefId def =
        dominant >= 0 ? slot_entries_[static_cast<std::size_t>(dominant)].def : kInvalidDef;
    const std::uint8_t gas_byte =
        (def != kInvalidDef && def <= 0xFF) ? static_cast<std::uint8_t>(def) : 0;
    const std::uint8_t conc_byte = gas_byte != 0 ? static_cast<std::uint8_t>(dominant_conc) : 0;
    if (tile.gas != gas_byte || tile.gas_conc != conc_byte) {
      tile.gas = gas_byte;
      tile.gas_conc = conc_byte;
      world.mark_dirty(cell.pos);
    }
  }
}

void GasSystem::compact() {
  // Swap-remove в обратном порядке: всё, что выше i, уже живо и не двигается
  // повторно; индекс ячейки правится сразу.
  for (std::size_t i = cells_.size(); i-- > 0;) {
    if (cells_[i].alive && cells_[i].mask != 0) {
      continue;
    }
    index_[linear(cells_[i].pos)] = 0;
    if (i + 1 != cells_.size()) {
      cells_[i] = cells_.back();
      index_[linear(cells_[i].pos)] = static_cast<std::int32_t>(i + 1);
    }
    cells_.pop_back();
  }
}

void GasSystem::compact_actors() {
  sources_.erase(std::remove_if(sources_.begin(), sources_.end(),
                                [](const GasSource& source) { return !source.alive; }),
                 sources_.end());
  vents_.erase(
      std::remove_if(vents_.begin(), vents_.end(), [](const GasVent& vent) { return !vent.alive; }),
      vents_.end());
  leaks_.erase(
      std::remove_if(leaks_.begin(), leaks_.end(), [](const GasLeak& leak) { return !leak.alive; }),
      leaks_.end());
}

bool GasSystem::ignition_near(World& world, Vec3i pos, std::uint16_t ignition_dk) const {
  if (ignition_dk == 0) {
    return false;
  }
  const std::uint16_t own = world.at(pos).temperature_dk;
  if (own != kInvalidTemperatureDk && own >= ignition_dk) {
    return true;
  }
  for (const auto& offset : kNeighborOffsets) {
    const int nx = static_cast<int>(pos.x) + offset[0];
    const int ny = static_cast<int>(pos.y) + offset[1];
    const int nz = static_cast<int>(pos.z) + offset[2];
    if (nx < 0 || ny < 0 || nz < 0 || nx >= size_.x || ny >= size_.y || nz >= size_.z) {
      continue;
    }
    const Vec3i next{static_cast<std::int16_t>(nx), static_cast<std::int16_t>(ny),
                     static_cast<std::int16_t>(nz)};
    const std::uint16_t temperature = world.at(next).temperature_dk;
    if (temperature != kInvalidTemperatureDk && temperature >= ignition_dk) {
      return true;
    }
  }
  return false;
}

bool GasSystem::blocking(const Tile& tile) noexcept {
  return (tile.flags & kGasTileFlagBlocking) != 0;
}

int GasSystem::total_of(const GasCell& cell) noexcept {
  return static_cast<int>(cell.total);
}

void GasSystem::add_units(GasCell& cell, int slot, int units) noexcept {
  cell.conc[static_cast<std::size_t>(slot)] = static_cast<std::uint8_t>(
      cell.conc[static_cast<std::size_t>(slot)] + static_cast<std::uint8_t>(units));
  cell.total = static_cast<std::uint16_t>(cell.total + static_cast<std::uint16_t>(units));
  cell.mask = static_cast<std::uint8_t>(cell.mask | bit_of(slot));
}

void GasSystem::take_units(GasCell& cell, int slot, int units) noexcept {
  cell.conc[static_cast<std::size_t>(slot)] = static_cast<std::uint8_t>(
      cell.conc[static_cast<std::size_t>(slot)] - static_cast<std::uint8_t>(units));
  cell.total = static_cast<std::uint16_t>(cell.total - static_cast<std::uint16_t>(units));
  if (cell.conc[static_cast<std::size_t>(slot)] == 0) {
    cell.mask = static_cast<std::uint8_t>(cell.mask & static_cast<std::uint8_t>(~bit_of(slot)));
  }
}

void GasSystem::push_event(const GasEvent& event) {
  if (events_.size() >= kGasMaxQueuedEvents) {
    ++dropped_events_;
    return;
  }
  events_.push_back(event);
}

} // namespace nd
