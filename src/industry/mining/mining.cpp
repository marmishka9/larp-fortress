// src/industry/mining/mining.cpp — автоматическая добыча (M6-MINING-01,
// M6-MINING-02).
//
// Зона: src/industry/mining/** (AGENTS.md §2). См. mining.hpp — модель.
//
// Реализация намеренно без аллокаций в тике: машины живут в одном векторе,
// проходы по нему — чтение тайла, обновление тайла и арифметика. Жидкости
// тикают 10 Гц через внутренний накопитель, твёрдые жилы — каждый тик 20 Гц.
// Профиль жилы считается один раз при постановке машины (чистый хеш), в тике
// остаются только целочисленные счётчики и float-накопители.

#include "mining.hpp"

#include <cmath>
#include <limits>

namespace nd {
namespace mining {

namespace {

constexpr std::uint64_t kGamma = 0x9E3779B97F4A7C15ull;

// splitmix64-финализатор: детерминированное перемешивание без состояния.
// Тот же приём используется в core/rng и других модулях; включать приватные
// заголовки чужих зон сюда нельзя, поэтому финализатор локальный.
std::uint64_t mix64(std::uint64_t value) noexcept {
  value += kGamma;
  value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
  value = (value ^ (value >> 27)) * 0x94D049BB133111EBull;
  return value ^ (value >> 31);
}

std::uint64_t axis_bits(std::int16_t value) noexcept {
  return static_cast<std::uint64_t>(static_cast<std::uint16_t>(value));
}

std::uint8_t clamp_quality(std::uint8_t value) noexcept {
  return value > kMaxQuality ? kMaxQuality : value;
}

} // namespace

VeinProfile vein_profile(Vec3i pos, DefId material, DefId fluid,
                         const VeinTuning& tuning) noexcept {
  std::uint64_t h = mix64(axis_bits(pos.x));
  h = mix64(h ^ axis_bits(pos.y));
  h = mix64(h ^ axis_bits(pos.z));
  h = mix64(h ^ static_cast<std::uint64_t>(material));
  h = mix64(h ^ (static_cast<std::uint64_t>(fluid) << 16));
  h = mix64(h ^ static_cast<std::uint64_t>(tuning.seed));
  const std::uint64_t h2 = mix64(h);

  const std::uint8_t qmin = clamp_quality(tuning.quality_min);
  std::uint8_t qmax = clamp_quality(tuning.quality_max);
  if (qmax < qmin) {
    qmax = qmin;
  }
  const std::uint32_t qspan = static_cast<std::uint32_t>(qmax - qmin) + 1u;

  float rmin = tuning.richness_min;
  float rmax = tuning.richness_max;
  if (!(rmin > 0.0f)) { // NaN и <= 0
    rmin = 1.0f;
  }
  if (!(rmax >= rmin)) {
    rmax = rmin;
  }
  const std::uint32_t step = static_cast<std::uint32_t>((h2 >> 32) % (kRichnessSteps + 1));
  const float unit = (rmax - rmin) / static_cast<float>(kRichnessSteps);

  VeinProfile profile;
  profile.quality = static_cast<std::uint8_t>(qmin + (h % qspan));
  profile.byproduct_quality = static_cast<std::uint8_t>(qmin + (h2 % qspan));
  profile.richness = rmin + unit * static_cast<float>(step);
  return profile;
}

MiningResource resource_in_tile(const Tile& tile, DefId coal_material, DefId oil_fluid) noexcept {
  if (tile.liquid != 0 && tile.liquid_level > 0) {
    const bool is_oil = oil_fluid != 0 && static_cast<DefId>(tile.liquid) == oil_fluid;
    return is_oil ? MiningResource::Oil : MiningResource::Water;
  }
  if (tile.material != 0) {
    const bool is_coal = coal_material != 0 && tile.material == coal_material;
    return is_coal ? MiningResource::Coal : MiningResource::Ore;
  }
  return MiningResource::None;
}

std::uint32_t MiningSystem::add_machine(Vec3i pos, const MiningSpec& spec) {
  // Одна машина на тайл: два бура на одной жиле вычерпали бы запас дважды.
  for (std::size_t i = 0; i < machines_.size(); ++i) {
    const Vec3i other = machines_[i].state.pos;
    if (other.x == pos.x && other.y == pos.y && other.z == pos.z) {
      return static_cast<std::uint32_t>(i);
    }
  }
  Machine machine;
  machine.spec = spec;
  machine.state.pos = pos;
  seed(machine);
  machines_.push_back(machine);
  return static_cast<std::uint32_t>(machines_.size() - 1);
}

MiningSystem::Machine* MiningSystem::machine(std::uint32_t index) noexcept {
  return valid(index) ? &machines_[index] : nullptr;
}

const MiningSystem::Machine* MiningSystem::machine(std::uint32_t index) const noexcept {
  return valid(index) ? &machines_[index] : nullptr;
}

bool MiningSystem::set_enabled(std::uint32_t index, bool enabled) noexcept {
  if (!valid(index)) {
    return false;
  }
  machines_[index].state.enabled = enabled;
  return true;
}

bool MiningSystem::set_powered(std::uint32_t index, bool powered) noexcept {
  if (!valid(index)) {
    return false;
  }
  machines_[index].state.powered = powered;
  return true;
}

bool MiningSystem::take_item_output(std::uint32_t index, ItemStack& out) noexcept {
  if (!valid(index)) {
    return false;
  }
  Machine& machine = machines_[index];
  MiningState& state = machine.state;
  if (state.pending_items == 0) {
    return false;
  }
  const std::uint32_t take = state.pending_items > 255u ? 255u : state.pending_items;
  ItemStack stack;
  stack.def = state.item_def;
  stack.material = machine.spec.output_material;
  stack.quality = state.quality;
  stack.count = static_cast<std::uint8_t>(take);
  state.pending_items -= take;
  out = stack;
  return true;
}

bool MiningSystem::take_byproduct_output(std::uint32_t index, ItemStack& out) noexcept {
  if (!valid(index)) {
    return false;
  }
  Machine& machine = machines_[index];
  MiningState& state = machine.state;
  if (state.pending_byproduct == 0) {
    return false;
  }
  const std::uint32_t take = state.pending_byproduct > 255u ? 255u : state.pending_byproduct;
  ItemStack stack;
  stack.def = machine.spec.byproduct_item;
  stack.material = machine.spec.byproduct_material;
  stack.quality = state.byproduct_quality;
  stack.count = static_cast<std::uint8_t>(take);
  state.pending_byproduct -= take;
  out = stack;
  return true;
}

bool MiningSystem::take_fluid_output(std::uint32_t index, float& litres, DefId& fluid) noexcept {
  if (!valid(index)) {
    return false;
  }
  MiningState& state = machines_[index].state;
  if (state.pending_litres <= kLitresEps) {
    return false;
  }
  litres = state.pending_litres;
  fluid = state.fluid_def;
  state.pending_litres = 0.0f;
  return true;
}

void MiningSystem::tick(float dt_seconds) {
  if (!(dt_seconds > 0.0f)) {
    return;
  }
  ++ticks_;

  // Твёрдые жилы — каждый тик 20 Гц. Жидкие машины только валидируются здесь,
  // их добыча выполняется шагами 10 Гц ниже.
  for (Machine& machine : machines_) {
    // Регенерация жилы — свойство пласта, а не машины: работает и без питания,
    // и при выключенном выключателе, и после истощения.
    regenerate(machine, dt_seconds);
    MiningState& state = machine.state;
    state.state = kStateIdle;
    if (!state.enabled || state.exhausted) {
      continue;
    }
    if (machine.spec.power_draw_w > 0.0f && !state.powered) {
      state.state = kStateBlocked;
      continue;
    }
    validate(machine);
    if (state.exhausted) {
      continue;
    }
    if (!can_extract(machine.spec.kind, state.resource)) {
      continue; // не тот ресурс для этой машины: idle, тайл не трогаем
    }
    state.state = kStateWorking;
    if (is_solid_resource(state.resource)) {
      extract_solid(machine, dt_seconds);
    }
  }

  // Жидкости — ровно 10 Гц, независимо от шага базового тика.
  fluid_accumulator_ += dt_seconds;
  while (fluid_accumulator_ + kProgressEps >= kFluidTickSeconds) {
    fluid_accumulator_ -= kFluidTickSeconds;
    for (Machine& machine : machines_) {
      if (machine.state.state != kStateWorking) {
        continue;
      }
      if (!is_fluid_resource(machine.state.resource)) {
        continue;
      }
      extract_fluid(machine, kFluidTickSeconds);
    }
  }

  recompute_stats();
}

void MiningSystem::seed(Machine& machine) const {
  MiningState& state = machine.state;
  const MiningSpec& spec = machine.spec;
  state.resource = MiningResource::None;
  state.exhausted = false;
  state.quality = 0;
  state.byproduct_quality = 0;
  state.richness = 1.0f;
  state.vein_material = 0;
  state.vein_fluid = 0;
  state.vein_capacity = 0;
  state.fluid_capacity_l = 0.0f;
  state.remaining_units = 0;
  state.remaining_litres = 0.0f;
  state.solid_fraction = 0.0f;
  state.regen_fraction_units = 0.0f;
  if (world_ == nullptr) {
    state.exhausted = true;
    return;
  }

  const Tile& tile = world_->at(state.pos);
  const MiningResource resource = resource_in_tile(tile, spec.coal_material, spec.oil_fluid);
  state.resource = resource;
  if (resource == MiningResource::None) {
    state.exhausted = true;
    return;
  }

  if (is_fluid_resource(resource)) {
    const VeinProfile profile = vein_profile(state.pos, 0, tile.liquid, spec.vein_tuning);
    state.quality = profile.quality;
    state.byproduct_quality = profile.byproduct_quality;
    state.richness = profile.richness;
    state.fluid_def = spec.output_fluid != 0 ? spec.output_fluid : tile.liquid;
    state.vein_fluid = tile.liquid;
    state.remaining_litres = static_cast<float>(tile.liquid_level) * kLitresPerLevel;
    state.fluid_capacity_l = spec.fluid_capacity_l > state.remaining_litres
                                 ? spec.fluid_capacity_l
                                 : state.remaining_litres;
    if (state.remaining_litres <= kLitresEps) {
      state.exhausted = true;
    }
    return;
  }

  const VeinProfile profile = vein_profile(state.pos, tile.material, 0, spec.vein_tuning);
  state.quality = profile.quality;
  state.byproduct_quality = profile.byproduct_quality;
  state.richness = profile.richness;
  state.vein_material = tile.material;
  state.item_def = resource == MiningResource::Coal
                       ? (spec.coal_item != 0 ? spec.coal_item : spec.ore_item)
                       : spec.ore_item;

  const double scaled =
      static_cast<double>(spec.vein_reserve) * static_cast<double>(profile.richness);
  std::uint32_t reserve = 0;
  if (scaled >= static_cast<double>(std::numeric_limits<std::uint32_t>::max())) {
    reserve = std::numeric_limits<std::uint32_t>::max();
  } else {
    reserve = static_cast<std::uint32_t>(std::lround(scaled));
  }
  state.remaining_units = reserve;
  state.vein_capacity = spec.vein_capacity > reserve ? spec.vein_capacity : reserve;
  if (state.remaining_units == 0) {
    state.exhausted = true;
  }
}

void MiningSystem::validate(Machine& machine) const {
  MiningState& state = machine.state;
  if (state.exhausted || world_ == nullptr) {
    state.exhausted = true;
    return;
  }
  const Tile& tile = world_->at(state.pos);
  const MiningResource resource =
      resource_in_tile(tile, machine.spec.coal_material, machine.spec.oil_fluid);
  if (resource == MiningResource::None || resource != state.resource) {
    // Пласт/жила исчезли не по нашей вине (снесли/разлили) — работа стоп.
    state.exhausted = true;
  }
}

void MiningSystem::regenerate(Machine& machine, float dt_seconds) {
  MiningState& state = machine.state;
  const MiningSpec& spec = machine.spec;

  if (is_solid_resource(state.resource)) {
    if (!(spec.regen_units_per_s > 0.0f) || state.vein_capacity == 0) {
      return;
    }
    if (state.remaining_units >= state.vein_capacity) {
      return; // полная жила не накапливает «заряд» регенерации
    }

    state.regen_fraction_units += spec.regen_units_per_s * dt_seconds;
    while (state.regen_fraction_units + kProgressEps >= 1.0f &&
           state.remaining_units < state.vein_capacity) {
      state.regen_fraction_units -= 1.0f;
      if (state.regen_fraction_units < 0.0f) {
        state.regen_fraction_units = 0.0f;
      }
      if (world_ != nullptr && state.vein_material != 0) {
        Tile& tile = world_->at(state.pos);
        if (tile.material == 0) {
          // Истощённая жила возвращается на карту ровно своим материалом.
          tile.material = state.vein_material;
          world_->mark_dirty(state.pos);
        }
      }
      ++state.remaining_units;
      ++state.regenerated_units;
      state.exhausted = false;
    }
    return;
  }

  if (is_fluid_resource(state.resource)) {
    if (!(spec.regen_litres_per_s > 0.0f) || !(state.fluid_capacity_l > 0.0f)) {
      return;
    }
    if (state.remaining_litres + kLitresEps >= state.fluid_capacity_l) {
      return;
    }

    const float before = state.remaining_litres;
    state.remaining_litres += spec.regen_litres_per_s * dt_seconds;
    if (state.remaining_litres > state.fluid_capacity_l) {
      state.remaining_litres = state.fluid_capacity_l;
    }
    state.regenerated_litres += state.remaining_litres - before;
    if (state.remaining_litres > kLitresEps) {
      state.exhausted = false;
      sync_fluid_tile(machine);
    }
  }
}

void MiningSystem::sync_fluid_tile(const Machine& machine) const {
  if (world_ == nullptr) {
    return;
  }
  const MiningState& state = machine.state;
  int level = static_cast<int>(std::ceil(state.remaining_litres / kLitresPerLevel));
  if (level < 0) {
    level = 0;
  }
  if (level > 7) {
    level = 7;
  }
  if (state.remaining_litres <= kLitresEps) {
    level = 0;
  }
  Tile& tile = world_->at(state.pos);
  tile.liquid = level == 0 ? 0 : static_cast<std::uint8_t>(state.vein_fluid);
  tile.liquid_level = static_cast<std::uint8_t>(level);
  world_->mark_dirty(state.pos);
}

void MiningSystem::accrue_byproduct_solid(Machine& machine) noexcept {
  const MiningSpec& spec = machine.spec;
  if (spec.byproduct_item == 0 || spec.byproduct_every_units == 0) {
    return;
  }
  MiningState& state = machine.state;
  ++state.byproduct_carry_units;
  if (state.byproduct_carry_units >= spec.byproduct_every_units) {
    state.byproduct_carry_units -= spec.byproduct_every_units;
    ++state.pending_byproduct;
    ++state.produced_byproduct;
  }
}

void MiningSystem::accrue_byproduct_fluid(Machine& machine, float litres) noexcept {
  const MiningSpec& spec = machine.spec;
  if (spec.byproduct_item == 0 || spec.byproduct_every_litres == 0 || !(litres > 0.0f)) {
    return;
  }
  MiningState& state = machine.state;
  const float threshold = static_cast<float>(spec.byproduct_every_litres);
  state.byproduct_carry_litres += litres;
  while (state.byproduct_carry_litres >= threshold) {
    state.byproduct_carry_litres -= threshold;
    ++state.pending_byproduct;
    ++state.produced_byproduct;
  }
}

void MiningSystem::extract_solid(Machine& machine, float dt_seconds) {
  MiningState& state = machine.state;
  if (state.remaining_units == 0) {
    finish_solid(machine);
    return;
  }

  state.solid_fraction += machine.spec.solid_rate_per_s * state.richness * dt_seconds;
  while (state.solid_fraction + kProgressEps >= 1.0f && state.remaining_units > 0) {
    state.solid_fraction -= 1.0f;
    if (state.solid_fraction < 0.0f) {
      state.solid_fraction = 0.0f;
    }
    --state.remaining_units;
    ++state.pending_items;
    ++state.produced_items;
    accrue_byproduct_solid(machine);
  }

  if (state.remaining_units == 0) {
    finish_solid(machine);
  }
}

void MiningSystem::extract_fluid(Machine& machine, float dt_seconds) {
  MiningState& state = machine.state;
  if (state.remaining_litres <= kLitresEps) {
    // Досушиваем остаток, чтобы он не пропал при завершении пласта.
    if (state.remaining_litres > 0.0f) {
      state.pending_litres += state.remaining_litres;
      state.produced_litres += state.remaining_litres;
      state.remaining_litres = 0.0f;
    }
    finish_fluid(machine);
    return;
  }

  float wanted = machine.spec.fluid_rate_l_per_s * state.richness * dt_seconds;
  if (!(wanted > 0.0f)) {
    return;
  }
  if (wanted > state.remaining_litres) {
    wanted = state.remaining_litres;
  }

  state.remaining_litres -= wanted;
  state.pending_litres += wanted;
  state.produced_litres += wanted;

  if (state.remaining_litres <= kLitresEps) {
    // Досушиваем пласт без потерь: остаток уходит в выход, а не в ноль.
    const float residual = state.remaining_litres > 0.0f ? state.remaining_litres : 0.0f;
    state.pending_litres += residual;
    state.produced_litres += residual;
    state.remaining_litres = 0.0f;
    accrue_byproduct_fluid(machine, wanted + residual);
    finish_fluid(machine);
    return;
  }

  accrue_byproduct_fluid(machine, wanted);
  sync_fluid_tile(machine);
}

void MiningSystem::finish_solid(Machine& machine) const {
  MiningState& state = machine.state;
  if (world_ != nullptr) {
    Tile& tile = world_->at(state.pos);
    tile.material = 0; // жила выработана и видимо исчезает
    world_->mark_dirty(state.pos);
  }
  state.solid_fraction = 0.0f;
  state.exhausted = true;
  state.state = kStateIdle;
}

void MiningSystem::finish_fluid(Machine& machine) const {
  MiningState& state = machine.state;
  if (world_ != nullptr) {
    Tile& tile = world_->at(state.pos);
    tile.liquid = 0;
    tile.liquid_level = 0;
    world_->mark_dirty(state.pos);
  }
  state.exhausted = true;
  state.state = kStateIdle;
}

void MiningSystem::recompute_stats() {
  Stats stats;
  for (const Machine& machine : machines_) {
    const MiningState& state = machine.state;
    ++stats.machines;
    if (state.exhausted) {
      ++stats.exhausted;
    } else if (state.state == kStateWorking) {
      ++stats.working;
    } else if (state.state == kStateBlocked) {
      ++stats.blocked;
    } else {
      ++stats.idle;
    }
    stats.produced_items += state.produced_items;
    stats.produced_litres += state.produced_litres;
    stats.produced_byproduct += state.produced_byproduct;
    stats.regenerated_items += state.regenerated_units;
    stats.regenerated_litres += state.regenerated_litres;
    stats.power_draw_w += machine.spec.power_draw_w;
    stats.heat_w += machine.spec.heat_w;
    stats.noise += machine.spec.noise;
  }
  stats.ticks = ticks_;
  stats_ = stats;
}

} // namespace mining
} // namespace nd
