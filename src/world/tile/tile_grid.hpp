#pragma once

// ---------------------------------------------------------------------------
// src/world/tile/tile_grid.hpp — storage for the world tile grid (M3-TILE-01).
//
// Zone: src/world/tile/** (AGENTS.md §2).
//
// The world is a dense, chunk-aligned grid of 16x16x16 chunks. `TileGrid` is
// the storage half: it maps tile coordinates to chunks and give O(1) access.
// `World::Impl` (src/world/world.cpp) owns one instance and applies the
// world-facing lazy-allocation policy. Active sets (fluid/temperature/gas) and
// the dirty/sleeping/entity flags already live in the contract's `Chunk`, so
// they are not duplicated: `activate`/`clear_active` below are the sanctioned
// way to mutate those lists.
//
// Memory: one chunk is 4096 * 16 B = 64 KiB of tiles plus three small vectors.
//   * 32^3 world   = 8 chunks  = 512 KiB of tile data;
//   * 256^3 world  = 4096 chunks = 256 MiB of tile data.
// `Tile`'s default member initializer keeps every fresh cell at
// kRoomTemperatureDk (docs/ARCHITECTURE.md §5).
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/world.hpp"

namespace nd {

// Which per-chunk active list a cell belongs to (docs/ARCHITECTURE.md §8).
enum class ActiveSet : std::uint8_t { Fluid, Temperature, Gas };

// Chunk storage with O(1) indexing. Extents are chunk-aligned in the contract;
// `reset` rounds a non-aligned extent up to the next chunk boundary so the
// chunk count never disagrees with the stored size.
class TileGrid {
public:
  TileGrid() = default;

  // (Re)allocates storage for `size` tiles. Every tile starts at
  // kRoomTemperatureDk because of Tile's default member initializer.
  void reset(Vec3i size);

  // True when the storage already covers exactly `size` (no reallocation).
  bool matches(Vec3i size) const noexcept;

  Vec3i size() const noexcept {
    return size_;
  }

  bool in_bounds(Vec3i p) const noexcept;

  // Out-of-bounds coordinates return a shared fallback tile rather than
  // crashing the tick; writes to it are discarded.
  Tile& at(Vec3i p);
  const Tile& at(Vec3i p) const;

  Chunk* chunk(ChunkPos p) noexcept;
  const Chunk* chunk(ChunkPos p) const noexcept;

  ChunkPos chunk_pos_of(Vec3i p) const noexcept;

  void mark_dirty(Vec3i p) noexcept;

  std::size_t chunk_count() const noexcept {
    return chunks_.size();
  }
  std::size_t tile_count() const noexcept;

private:
  std::size_t chunk_index(ChunkPos p) const noexcept;
  static std::size_t chunk_dim(std::int16_t extent) noexcept;

  Vec3i size_{};
  std::uint16_t chunks_x_ = 0;
  std::uint16_t chunks_y_ = 0;
  std::uint16_t chunks_z_ = 0;
  std::vector<Chunk> chunks_;
};

// Chunk-local tile index (0..4095); x is the fastest axis.
std::uint16_t local_index(Vec3i p) noexcept;

// Active-set accessors. `local` is a chunk-local tile index.
std::vector<std::uint16_t>& active_list(Chunk& c, ActiveSet set) noexcept;
const std::vector<std::uint16_t>& active_list(const Chunk& c, ActiveSet set) noexcept;

// Appends `local` unless it is already present; returns true when added.
bool activate(Chunk& c, ActiveSet set, std::uint16_t local);
// Clears the whole list for `set` (the chunk sleeps again).
void clear_active(Chunk& c, ActiveSet set) noexcept;
bool is_active(const Chunk& c, ActiveSet set, std::uint16_t local) noexcept;

} // namespace nd
