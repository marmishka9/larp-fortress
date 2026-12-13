#pragma once

// ---------------------------------------------------------------------------
// src/world/tile/tile_grid.hpp — storage and LRU residency for the world tile
// grid (M3-TILE-01, M3-CHUNK-02).
//
// Zone: src/world/tile/** (AGENTS.md §2).
//
// The world is a dense, chunk-aligned grid of 16x16x16 chunks. `TileGrid` is
// the storage half: it maps tile coordinates to chunks and gives O(1) access.
// `World::Impl` (src/world/world.cpp) owns one instance; the public `World` API
// (include/contracts/world.hpp) is unchanged, so residency is configured and
// observed here, not through the contract.
//
// Lazy loading. A chunk is *logical* from `reset()` on (an entry exists in the
// slot table), but its 64 KiB payload is only materialised on the first access
// through `chunk()`/`at()`. A never-touched chunk therefore costs a couple of
// pointers, not 4096 tiles. This matches the "lazy-allocation policy" the world
// module already documents for `World::Impl`.
//
// LRU streaming. A resident-set limit (`set_resident_limit`/`set_memory_budget`)
// bounds how many full chunks stay hot. When a load would exceed it, the least
// recently used chunk is evicted:
//   * a *clean* chunk (no flags, no version bump, no active cells) is simply
//     dropped — it reloads as the default room-temperature chunk, exactly like
//     a freshly generated one;
//   * a chunk that carries state (dirty flag, version, active sets) is moved to
//     a spill slot first, so no dirty write is lost; reloading rehydrates the
//     very same `Chunk` (tiles, active lists, version, flags).
// The spill slots stand in for the save/streaming layer: they are the "where
// the dirty chunk went" buffer until a real on-disk store exists. The memory
// budget bounds the hot resident set, which is what tick systems touch.
// With the default limit of 0 (unlimited) nothing is ever evicted, so pointers
// returned by `chunk()` stay stable and the pre-streaming behaviour is kept.
//
// LRU bookkeeping is an intrusive doubly linked list over the slot table
// (head = most recent, tail = least recent). Every operation is O(1) and no
// hash table or per-access allocation is used (docs/PERFORMANCE.md §10).
//
// Memory: one chunk is 4096 * 16 B = 64 KiB of tiles plus three small vectors.
//   * 32^3 world   = 8 chunks   = 512 KiB if all resident;
//   * 256^3 world  = 4096 chunks = 256 MiB if all resident, but only
//     `resident_limit * 64 KiB` once the residency limit is set.
// `Tile`'s default member initializer keeps every loaded cell at
// kRoomTemperatureDk (docs/ARCHITECTURE.md §5).
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <memory>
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
  ~TileGrid() = default;

  // Owned storage (unique_ptr slots); copying a grid would alias residency
  // state, so it is deleted. The world keeps its grid behind an opaque Impl.
  TileGrid(const TileGrid&) = delete;
  TileGrid& operator=(const TileGrid&) = delete;

  // (Re)creates the logical slot table for `size` tiles. Chunk payloads are
  // allocated lazily on first access, so this no longer reserves 64 KiB per
  // chunk. A configured residency limit survives the reset.
  void reset(Vec3i size);

  // True when the storage already covers exactly `size` (no reallocation).
  bool matches(Vec3i size) const noexcept;

  Vec3i size() const noexcept {
    return size_;
  }

  bool in_bounds(Vec3i p) const noexcept;

  // Out-of-bounds coordinates return a shared fallback tile rather than
  // crashing the tick; writes to it are discarded. A const access to a chunk
  // that is not resident also yields the fallback (the world never enables a
  // residency limit, so this only happens in direct streaming tests).
  Tile& at(Vec3i p);
  const Tile& at(Vec3i p) const;

  // Non-const access loads the chunk (and may evict an LRU victim) so the
  // returned pointer is always valid. Const access never mutates residency:
  // it returns the resident chunk or nullptr when the chunk is not loaded.
  Chunk* chunk(ChunkPos p);
  const Chunk* chunk(ChunkPos p) const noexcept;

  ChunkPos chunk_pos_of(Vec3i p) const noexcept;

  // Loads the owning chunk if needed and sets kChunkFlagDirty on it.
  void mark_dirty(Vec3i p);

  // Logical chunk count (independent of residency).
  std::size_t chunk_count() const noexcept {
    return slots_.size();
  }
  std::size_t tile_count() const noexcept;

  // --- Residency / streaming (M3-CHUNK-02) --------------------------------

  // Caps the number of resident (loaded) chunks. 0 = unlimited (default). A
  // smaller limit evicts LRU chunks immediately, flushing dirty ones to spill.
  void set_resident_limit(std::size_t max_chunks) noexcept;
  std::size_t resident_limit() const noexcept {
    return resident_limit_;
  }

  // Sets the resident budget in bytes of tile payload. 0 = unlimited; a budget
  // smaller than one chunk still allows one resident chunk. The limit is
  // derived from kResidentChunkBytes, so it covers tiles only, not the small
  // per-chunk vectors.
  void set_memory_budget(std::size_t bytes) noexcept;

  std::size_t resident_count() const noexcept {
    return resident_count_;
  }
  std::size_t resident_bytes() const noexcept;
  std::size_t chunk_loads() const noexcept {
    return loads_;
  }
  std::size_t chunk_evictions() const noexcept {
    return evictions_;
  }
  bool is_resident(ChunkPos p) const noexcept;

  // Payload size of one chunk; the unit used by set_memory_budget().
  static constexpr std::size_t kResidentChunkBytes = sizeof(Chunk);

private:
  static constexpr std::size_t kNoSlot = static_cast<std::size_t>(-1);

  // One logical chunk. `resident` is the loaded payload; `spill` holds a dirty
  // chunk that was evicted, ready to be rehydrated. Empty slots are default
  // (room-temperature) chunks that were never touched or were dropped clean.
  struct Slot {
    std::unique_ptr<Chunk> resident;
    std::unique_ptr<Chunk> spill;
    std::size_t prev = kNoSlot; // LRU link towards more-recent chunks
    std::size_t next = kNoSlot; // LRU link towards less-recent chunks
  };

  std::size_t chunk_index(ChunkPos p) const noexcept;
  static std::size_t chunk_dim(std::int16_t extent) noexcept;

  // A chunk must be preserved across eviction when it carries any state; a
  // clean default chunk can be regenerated for free.
  static bool keeps_state(const Chunk& c) noexcept;

  void link_front(std::size_t idx) noexcept;
  void unlink(std::size_t idx) noexcept;
  void touch(std::size_t idx) noexcept;
  void evict(std::size_t idx) noexcept;

  Vec3i size_{};
  std::uint16_t chunks_x_ = 0;
  std::uint16_t chunks_y_ = 0;
  std::uint16_t chunks_z_ = 0;
  std::vector<Slot> slots_;

  std::size_t head_ = kNoSlot; // most recently used
  std::size_t tail_ = kNoSlot; // least recently used
  std::size_t resident_count_ = 0;
  std::size_t resident_limit_ = 0; // 0 = unlimited
  std::size_t loads_ = 0;          // cumulative chunk materialisations
  std::size_t evictions_ = 0;      // cumulative LRU evictions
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
