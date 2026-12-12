#pragma once

// ---------------------------------------------------------------------------
// contracts/world.hpp
// Stability: FROZEN (docs/CONTRACTS.md §1.1).
//
// Tile/chunk storage. Tiles are not entities: they live in dense arrays.
// Temperature is stored as deci-kelvin (temperature_dk) everywhere in the
// engine; JSON and UI convert at the boundary (kelvin_to_dk / dk_to_kelvin).
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/core.hpp"

namespace nd {

// 16 bytes per tile, 4096 tiles per 16^3 chunk (docs/ARCHITECTURE.md §5).
struct Tile {
  std::uint8_t type = 0;            // surface/wall material type id
  std::uint8_t liquid = 0;          // FluidId, 0 = none
  std::uint8_t liquid_level = 0;    // 0..7
  std::uint8_t gas = 0;             // GasId, 0 = none
  std::uint8_t gas_conc = 0;        // 0..255
  std::uint8_t light = 0;           // 0..255
  std::uint16_t flags = 0;          // passability/support/danger bits
  std::uint16_t material = 0;       // MaterialId
  std::uint16_t temperature_dk = 0; // deci-kelvin, 0..6553.5 K
  std::uint32_t reserved = 0;
};
static_assert(sizeof(Tile) == 16, "Tile must stay 16 bytes");
static_assert(offsetof(Tile, material) == 8, "Tile layout is part of the save format");
static_assert(offsetof(Tile, temperature_dk) == 10, "Tile layout is part of the save format");
static_assert(offsetof(Tile, reserved) == 12, "Tile layout is part of the save format");

// Deci-kelvin conversion helpers (boundary code only: JSON, UI, debug tools).
inline constexpr double kKelvinPerDeciKelvin = 0.1;
inline constexpr std::uint16_t kMaxTemperatureDk = 65535;

constexpr double dk_to_kelvin(std::uint16_t temperature_dk) noexcept {
  return static_cast<double>(temperature_dk) * kKelvinPerDeciKelvin;
}

constexpr std::uint16_t kelvin_to_dk(double kelvin) noexcept {
  if (!(kelvin > 0.0)) { // also rejects NaN
    return 0;
  }
  const double scaled = kelvin * 10.0 + 0.5;
  return scaled >= static_cast<double>(kMaxTemperatureDk) ? kMaxTemperatureDk
                                                          : static_cast<std::uint16_t>(scaled);
}

// Chunk flags stored in Chunk::flags.
inline constexpr std::uint16_t kChunkFlagDirty = 1u << 0;
inline constexpr std::uint16_t kChunkFlagSleeping = 1u << 1;
inline constexpr std::uint16_t kChunkFlagHasEntities = 1u << 2;

struct ChunkPos {
  std::int16_t x = 0;
  std::int16_t y = 0;
  std::int16_t z = 0;
};

struct Chunk {
  static constexpr int SIZE = 16;
  static constexpr int TILE_COUNT = SIZE * SIZE * SIZE;

  std::array<Tile, TILE_COUNT> tiles{};
  // Local tile indices (0..4095) of non-sleeping cells. Owned by the chunk.
  std::vector<std::uint16_t> fluid_active;
  std::vector<std::uint16_t> temp_active;
  std::vector<std::uint16_t> gas_active;
  std::uint32_t version = 0; // bumped on any tile write
  std::uint16_t flags = 0;   // kChunkFlag* bits
};
static_assert(Chunk::SIZE == 16, "Chunk size is part of the save format");
static_assert(Chunk::TILE_COUNT == 4096, "Chunk tile count is part of the format");
static_assert(Chunk::TILE_COUNT <= 0xFFFF, "Active lists store uint16 indices");

struct World {
  Vec3i size{};

  Tile& at(Vec3i p);
  const Tile& at(Vec3i p) const;
  Chunk* chunk(ChunkPos p);
  bool in_bounds(Vec3i p) const;
  void mark_dirty(Vec3i p);
};

// Pathfinding admission control (docs/ARCHITECTURE.md §7). A request is
// time-sliced: the search may continue on the next tick if it reports
// partial == true. `agent` is the raw EntityId value; validity must be
// re-checked against the registry before use.
struct PathRequest {
  Vec3i from{};
  Vec3i to{};
  std::uint32_t agent = 0;
  std::uint16_t max_cost = 0;
  std::uint8_t traffic_class = 0;
  std::uint8_t priority = 0;       // 0 = highest
  std::uint32_t deadline_tick = 0; // cancel after this tick
  std::uint32_t budget_nodes = 0;  // node quota for this tick
};

struct PathResult {
  std::vector<Vec3i> points; // owned; tile centers, start exclusive
  std::uint32_t cost = 0;
  bool found = false;
  bool partial = false; // time-sliced: continue on the next tick
};

struct SpatialIndex {
  void insert(EntityId e, Vec3i p);
  void update(EntityId e, Vec3i p);
  void remove(EntityId e);
  void query_radius(Vec3i center, float radius, std::vector<EntityId>& out) const;
};

} // namespace nd
