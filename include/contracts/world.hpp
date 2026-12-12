#pragma once

// ---------------------------------------------------------------------------
// contracts/world.hpp
// Stability: PROVISIONAL until the M2 gate (docs/CONTRACTS.md §1.1).
//
// Tile/chunk storage. Tiles are not entities: they live in dense arrays.
// Temperature is stored as deci-kelvin (temperature_dk) everywhere in the
// engine; the constants and converters live in core.hpp so world, entities and
// worldgen share one definition. JSON and UI convert at the boundary.
//
// Coordinate spaces: tiles are stored as integer Vec3i indices; the physical
// size of one tile is kTileSizeX/Y/Z metres. Physics code works in metres
// (core.hpp Vec3f) and converts here.
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/core.hpp"

namespace nd {

// Physical tile size (docs/SPEC.md §2.2): 2 m x 2 m horizontally, 2.5 m
// vertically. Use these when converting tile coordinates to/from Vec3f metres.
inline constexpr float kTileSizeX = 2.0f; // metres
inline constexpr float kTileSizeY = 2.0f; // metres
inline constexpr float kTileSizeZ = 2.5f; // metres

// 16 bytes per tile, 4096 tiles per 16^3 chunk (docs/ARCHITECTURE.md §5).
// A default-constructed Tile is at room temperature (kRoomTemperatureDk).
struct Tile {
  std::uint8_t type = 0;         // surface/wall material type id
  std::uint8_t liquid = 0;       // FluidId, 0 = none
  std::uint8_t liquid_level = 0; // 0..7
  std::uint8_t gas = 0;          // GasId, 0 = none
  std::uint8_t gas_conc = 0;     // 0..255
  std::uint8_t light = 0;        // 0..255
  std::uint16_t flags = 0;       // passability/support/danger bits
  std::uint16_t material = 0;    // MaterialId
  // deci-kelvin. kInvalidTemperatureDk (0xFFFF) means "not tracked".
  std::uint16_t temperature_dk = kRoomTemperatureDk;
  std::uint32_t reserved = 0;
};
static_assert(sizeof(Tile) == 16, "Tile must stay 16 bytes");
static_assert(offsetof(Tile, material) == 8, "Tile layout is part of the save format");
static_assert(offsetof(Tile, temperature_dk) == 10, "Tile layout is part of the save format");
static_assert(offsetof(Tile, reserved) == 12, "Tile layout is part of the save format");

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

// Tile grid. `size` is the chunk-aligned extent in tiles; storage and active
// sets live behind `impl` (owned by the world module).
struct World {
  struct Impl;
  Impl* impl = nullptr;

  Vec3i size{};

  World() noexcept = default;
  ~World();
  World(const World&) = delete;
  World& operator=(const World&) = delete;
  World(World&& other) noexcept;
  World& operator=(World&& other) noexcept;

  Tile& at(Vec3i p);
  const Tile& at(Vec3i p) const;
  Chunk* chunk(ChunkPos p);
  bool in_bounds(Vec3i p) const;
  void mark_dirty(Vec3i p);
};

// ---------------------------------------------------------------------------
// Pathfinding (docs/ARCHITECTURE.md §7)
//
// A search is an object, not a one-shot call: PathService creates a PathSearch
// (opaque state + a stable search_id), then the scheduler advances it with
// step(budget_nodes) across one or more ticks. Progress survives ticks; stats
// are reported through PathResult keyed by search_id, so a request is never
// silently reset between slices.
// ---------------------------------------------------------------------------

using PathSearchId = std::uint32_t;
inline constexpr PathSearchId kInvalidPathSearch = 0;

// Admission control for a new search. `agent` is the raw numeric value of an
// EntityId; validity must be re-checked against the registry before use.
struct PathRequest {
  PathSearchId search_id = kInvalidPathSearch; // assigned by PathService, 0 = unassigned
  Vec3i from{};
  Vec3i to{};
  std::uint32_t agent = 0;
  std::uint16_t max_cost = 0;
  std::uint8_t traffic_class = 0;
  std::uint8_t priority = 0;       // 0 = highest
  std::uint32_t deadline_tick = 0; // cancel after this tick
  std::uint32_t budget_nodes = 0;  // node quota for this tick
};

// Result of the most recent slice. `partial` means the search is still alive;
// the caller keeps the PathSearch and calls step() again. `search_id` lets the
// caller match a result to the search that produced it.
struct PathResult {
  PathSearchId search_id = kInvalidPathSearch;
  std::vector<Vec3i> points; // owned; tile centers, start exclusive
  std::uint32_t cost = 0;
  bool found = false;
  bool partial = false; // time-sliced: continue on the next tick
};

// Resumable search state. `impl` owns the open set / parent links / cost map;
// `done` is true once step() has produced a final result (found or failed).
struct PathSearch {
  struct Impl;
  Impl* impl = nullptr;

  PathSearchId search_id = kInvalidPathSearch;
  bool done = false;

  PathSearch() noexcept = default;
  ~PathSearch();
  PathSearch(const PathSearch&) = delete;
  PathSearch& operator=(const PathSearch&) = delete;
  PathSearch(PathSearch&& other) noexcept;
  PathSearch& operator=(PathSearch&& other) noexcept;

  // Expands at most `budget_nodes` nodes and returns the current slice. Sets
  // `done` when the search has finished (found or exhausted); the caller keeps
  // the object between ticks to resume a partial search.
  PathResult step(std::uint32_t budget_nodes);
};

// Spatial hash/grid for entity neighbourhood queries. State is behind `impl`.
struct SpatialIndex {
  struct Impl;
  Impl* impl = nullptr;

  SpatialIndex() noexcept = default;
  ~SpatialIndex();
  SpatialIndex(const SpatialIndex&) = delete;
  SpatialIndex& operator=(const SpatialIndex&) = delete;
  SpatialIndex(SpatialIndex&& other) noexcept;
  SpatialIndex& operator=(SpatialIndex&& other) noexcept;

  void insert(EntityId e, Vec3i p);
  void update(EntityId e, Vec3i p);
  void remove(EntityId e);
  void query_radius(Vec3i center, float radius, std::vector<EntityId>& out) const;
};

} // namespace nd
