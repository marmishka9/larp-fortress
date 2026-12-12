#pragma once

// ---------------------------------------------------------------------------
// src/world/path/path_cost.hpp — tile rules used by pathfinding (M4-PATH-01).
//
// Zone: src/world/path/** (AGENTS.md §2).
//
// `include/contracts/world.hpp` reserves `Tile::flags` for "passability /
// support / danger bits" but does not freeze the individual bit assignments
// yet (see the contract_request in the M4-PATH-01 report). Until the world
// contract freezes them, this header owns the path module's interpretation:
//
//   bit 0 — blocking: solid tile, never entered by a path;
//   bit 1 — door: passable, but costs extra to open/push through;
//   bit 2 — danger: passable, but agents avoid it when an alternative exists;
//   bit 3 — water: passable, but slow.
//
// Tile type ids mirror the conventional ids used by render/glyph and the data
// defs (empty/floor/wall/road/ramp/door). Walls are blocking by type as well,
// so a caller that only sets `type` still gets sane behaviour. If the data
// registry later gains a movement-cost table, `entry_cost` is the single place
// to consult it.
//
// Costs are integer "moves": an axis step base is 10, a diagonal step base is
// 14 (the usual 10/14 octile approximation of sqrt(2)). Everything is integer
// to keep A* deterministic and free of floating-point ties.
// ---------------------------------------------------------------------------

#include <cstdint>

#include "contracts/world.hpp"

namespace nd::path {

inline constexpr std::uint8_t kTileTypeEmpty = 0;
inline constexpr std::uint8_t kTileTypeFloor = 1;
inline constexpr std::uint8_t kTileTypeWall = 2;
inline constexpr std::uint8_t kTileTypeRoad = 3;
inline constexpr std::uint8_t kTileTypeRamp = 4;
inline constexpr std::uint8_t kTileTypeDoor = 5;

inline constexpr std::uint16_t kTileFlagBlocking = 1u << 0;
inline constexpr std::uint16_t kTileFlagDoor = 1u << 1;
inline constexpr std::uint16_t kTileFlagDanger = 1u << 2;
inline constexpr std::uint16_t kTileFlagWater = 1u << 3;

inline constexpr int kAxisStepCost = 10;
inline constexpr int kDiagonalStepCost = 14;

// Cheapest possible step after tile modifiers (a road tile is 2 cheaper). The
// A* heuristic uses these lows so it stays admissible on every tile type.
inline constexpr int kMinAxisStepCost = kAxisStepCost - 2;
inline constexpr int kMinDiagonalStepCost = kDiagonalStepCost - 2;

// Extra cost (may be negative for roads) relative to a plain floor tile.
inline int tile_extra(const Tile& tile) noexcept {
  int extra = 0;
  switch (tile.type) {
  case kTileTypeRoad:
    extra -= 2;
    break;
  case kTileTypeRamp:
    extra += 2;
    break;
  case kTileTypeDoor:
    extra += 5;
    break;
  default:
    break;
  }
  if ((tile.flags & kTileFlagDoor) != 0) {
    extra += 5;
  }
  if ((tile.flags & kTileFlagDanger) != 0) {
    extra += 20;
  }
  if ((tile.flags & kTileFlagWater) != 0) {
    extra += 6;
  }
  if (tile.liquid != 0) {
    extra += 2 * static_cast<int>(tile.liquid_level & 0x7u);
  }
  return extra;
}

// A tile is enterable unless it is a wall or carries the blocking bit. The
// start tile is exempted by the search itself: an agent stuck inside geometry
// must still be able to walk out.
inline bool passable(const Tile& tile) noexcept {
  if (tile.type == kTileTypeWall) {
    return false;
  }
  return (tile.flags & kTileFlagBlocking) == 0;
}

// Cost of entering `tile` with an axis or diagonal step.
inline std::uint32_t entry_cost(const Tile& tile, bool diagonal) noexcept {
  int value = (diagonal ? kDiagonalStepCost : kAxisStepCost) + tile_extra(tile);
  if (value < 1) {
    value = 1;
  }
  return static_cast<std::uint32_t>(value);
}

} // namespace nd::path
