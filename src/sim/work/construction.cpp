// src/sim/work/construction.cpp — постройка/снос и материалы (M4-WORK-01).

#include "construction.hpp"

#include <algorithm>
#include <cstdint>

#include "stockpile.hpp"

namespace nd {
namespace work {

bool place_tile(World& world, Vec3i target, const BuildSpec& spec) {
  if (!world.in_bounds(target)) {
    return false;
  }
  Tile& tile = world.at(target);
  tile.type = spec.tile_type;
  tile.material = spec.material;
  tile.flags = 0;
  if (spec.tile_type == kTileTypeWall) {
    tile.flags |= kTileFlagBlocking;
  }
  if (spec.tile_type == kTileTypeDoor) {
    tile.flags |= kTileFlagDoor;
  }
  // Всё, что ставит place_tile, поставлено игроком: снос вернёт материалы.
  tile.flags |= kTileFlagPlayerBuilt;
  tile.liquid = 0;
  tile.liquid_level = 0;
  tile.gas = 0;
  tile.gas_conc = 0;
  world.mark_dirty(target);
  return true;
}

bool clear_tile(World& world, Vec3i target) {
  if (!world.in_bounds(target)) {
    return false;
  }
  Tile& tile = world.at(target);
  tile.type = kTileTypeEmpty;
  tile.flags = 0;
  tile.material = 0;
  tile.liquid = 0;
  tile.liquid_level = 0;
  tile.gas = 0;
  tile.gas_conc = 0;
  world.mark_dirty(target);
  return true;
}

bool harvest_tile(World& world, Vec3i target) {
  if (!world.in_bounds(target)) {
    return false;
  }
  Tile& tile = world.at(target);
  tile.type = kTileTypeFloor;
  tile.flags = 0;
  tile.material = 0;
  tile.liquid = 0;
  tile.liquid_level = 0;
  tile.gas = 0;
  tile.gas_conc = 0;
  world.mark_dirty(target);
  return true;
}

bool ConstructionSystem::affordable(const BuildSpec& spec) const noexcept {
  if (spec.item_count == 0) {
    return true;
  }
  if (store_ == nullptr || spec.item == 0) {
    return false;
  }
  return store_->count_of(spec.item) >= spec.item_count;
}

bool ConstructionSystem::consume(const BuildSpec& spec) {
  if (spec.item_count == 0) {
    return true;
  }
  if (store_ == nullptr || spec.item == 0) {
    return false;
  }
  ItemStack taken;
  return store_->take(spec.item, spec.item_count, taken);
}

bool ConstructionSystem::refund(const BuildSpec& spec) const {
  if (spec.item_count == 0) {
    return true;
  }
  if (store_ == nullptr || spec.item == 0) {
    return false;
  }
  std::uint16_t remaining = spec.item_count;
  bool ok = true;
  while (remaining > 0) {
    ItemStack stack;
    stack.def = spec.item;
    stack.material = spec.material;
    const std::uint16_t chunk = std::min<std::uint16_t>(remaining, 255);
    stack.count = static_cast<std::uint8_t>(chunk);
    ok = store_->add(stack) && ok;
    remaining = static_cast<std::uint16_t>(remaining - chunk);
  }
  return ok;
}

bool ConstructionSystem::place(World& world, Vec3i target, const BuildSpec& spec) const {
  return place_tile(world, target, spec);
}

bool ConstructionSystem::remove(World& world, Vec3i target, const BuildSpec& spec) const {
  if (!world.in_bounds(target) || tile_empty(world.at(target))) {
    return false;
  }
  // Возврат материалов — только за постройку игрока. Природная стена/дерево
  // снимаются молча: камень из недр мира не материализуется на складе.
  const bool player_built = (world.at(target).flags & kTileFlagPlayerBuilt) != 0;
  if (!clear_tile(world, target)) {
    return false;
  }
  if (player_built && spec.item_count > 0) {
    refund(spec);
  }
  return true;
}

} // namespace work
} // namespace nd
