// src/industry/mining/mining.cpp — автоматическая добыча (M6-MINING-01).
//
// Зона: src/industry/mining/** (AGENTS.md §2). См. mining.hpp — модель.
//
// Реализация намеренно без аллокаций в тике: машины живут в одном векторе,
// проходы по нему — чтение тайла, обновление тайла и арифметика. Жидкости
// тикают 10 Гц через внутренний накопитель, твёрдые жилы — каждый тик 20 Гц.

#include "mining.hpp"

#include <cmath>

namespace nd {
namespace mining {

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
  stack.count = static_cast<std::uint8_t>(take);
  state.pending_items -= take;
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
  state.resource = MiningResource::None;
  state.exhausted = false;
  if (world_ == nullptr) {
    state.exhausted = true;
    return;
  }

  const Tile& tile = world_->at(state.pos);
  const MiningResource resource =
      resource_in_tile(tile, machine.spec.coal_material, machine.spec.oil_fluid);
  state.resource = resource;
  if (resource == MiningResource::None) {
    state.exhausted = true;
    return;
  }

  if (is_fluid_resource(resource)) {
    state.fluid_def = machine.spec.output_fluid != 0 ? machine.spec.output_fluid : tile.liquid;
    state.remaining_litres = static_cast<float>(tile.liquid_level) * kLitresPerLevel;
    if (state.remaining_litres <= kLitresEps) {
      state.exhausted = true;
    }
    return;
  }

  state.item_def =
      resource == MiningResource::Coal
          ? (machine.spec.coal_item != 0 ? machine.spec.coal_item : machine.spec.ore_item)
          : machine.spec.ore_item;
  state.remaining_units = machine.spec.vein_reserve;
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

void MiningSystem::extract_solid(Machine& machine, float dt_seconds) {
  MiningState& state = machine.state;
  if (state.remaining_units == 0) {
    finish_solid(machine);
    return;
  }

  state.solid_fraction += machine.spec.solid_rate_per_s * dt_seconds;
  while (state.solid_fraction + kProgressEps >= 1.0f && state.remaining_units > 0) {
    state.solid_fraction -= 1.0f;
    if (state.solid_fraction < 0.0f) {
      state.solid_fraction = 0.0f;
    }
    --state.remaining_units;
    ++state.pending_items;
    ++state.produced_items;
  }

  if (state.remaining_units == 0) {
    finish_solid(machine);
  }
}

void MiningSystem::extract_fluid(Machine& machine, float dt_seconds) {
  MiningState& state = machine.state;
  if (state.remaining_litres <= kLitresEps) {
    finish_fluid(machine);
    return;
  }

  float wanted = machine.spec.fluid_rate_l_per_s * dt_seconds;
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
    state.remaining_litres = 0.0f;
    finish_fluid(machine);
    return;
  }

  if (world_ != nullptr) {
    Tile& tile = world_->at(state.pos);
    int level = static_cast<int>(std::ceil(state.remaining_litres / kLitresPerLevel));
    if (level < 0) {
      level = 0;
    }
    if (level > 7) {
      level = 7;
    }
    tile.liquid_level = static_cast<std::uint8_t>(level);
    world_->mark_dirty(state.pos);
  }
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
    stats.power_draw_w += machine.spec.power_draw_w;
    stats.heat_w += machine.spec.heat_w;
    stats.noise += machine.spec.noise;
  }
  stats.ticks = ticks_;
  stats_ = stats;
}

} // namespace mining
} // namespace nd
