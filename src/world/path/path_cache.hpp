#pragma once

// ---------------------------------------------------------------------------
// src/world/path/path_cache.hpp — bounded LRU cache for finished paths
// (M4-PATH-02).
//
// Zone: src/world/path/** (AGENTS.md §2).
//
// Repeat requests dominate pathfinding load: the same agent re-plans towards
// the same target every few ticks, and many agents share corridors
// (docs/PERFORMANCE.md §4: "пути 32–512 тайлов + массовая инвалидация"). The
// A* itself is unchanged (path_search.cpp); the cache sits between the caller
// and the search object, so no contract signature moves:
//
//   PathService::create(world, request)   // cache lookup happens here
//
// Semantics kept by the cache:
//   * a hit returns the *same* result the direct search produces (points, cost,
//     found), so a cached path is never longer than a fresh one — the tile grid
//     is immutable between the two calls by construction of the stamp;
//   * admission control still wins: deadline/cancellation are checked by
//     PathSearch::step() before a pre-filled result is released;
//   * the cache is bounded (capacity entries, LRU eviction) and never grows
//     with the number of distinct requests.
//
// Invalidation. `World` has no version counter of its own, so a `RegionStamp`
// snapshots the per-chunk `Chunk::version` and the `kChunkFlagDirty` bit of
// every chunk covering the search bounding box (expanded by one chunk). The
// entry is valid only while the same `World` storage holds the same extent and
// every stamped chunk keeps its version/dirty pair. Consequences:
//   * a tile write that goes through `World::mark_dirty()` (the codebase
//     convention, see src/main.cpp) or that bumps `Chunk::version` invalidates
//     the entry;
//   * a write that does neither is invisible to the cache — callers that bypass
//     `mark_dirty` must call `PathService::clear_path_cache()`;
//   * a path whose bounding box spans more than `kMaxStampChunks` chunks is not
//     cached: validating it would cost more than re-planning it.
//
// Memory: one entry stores the result vector plus a small (<= 64 * 8 B) stamp,
// so the default capacity of 64 entries is well under a megabyte.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/world.hpp"

namespace nd::path {

// Entries kept by default. The working set of one AI tick (docs/PERFORMANCE.md
// §4: queue up to 1000 requests, 200/s sustained) is far smaller.
inline constexpr std::size_t kDefaultPathCacheCapacity = 64;

// Upper bound on the stamped chunk count. Bigger bounding boxes are not cached.
inline constexpr std::size_t kMaxStampChunks = 64;

// The request fields that change the produced path. `agent`, `priority`,
// `deadline_tick` and `budget_nodes` are scheduler metadata: they never alter
// the geometry of the route, so they are not part of the key.
struct CacheKey {
  Vec3i from{};
  Vec3i to{};
  std::uint16_t max_cost = 0;
  std::uint8_t traffic_class = 0;

  bool operator==(const CacheKey& other) const noexcept {
    return from.x == other.from.x && from.y == other.from.y && from.z == other.from.z &&
           to.x == other.to.x && to.y == other.to.y && to.z == other.to.z &&
           max_cost == other.max_cost && traffic_class == other.traffic_class;
  }
};

struct ChunkStamp {
  ChunkPos pos{};
  std::uint32_t version = 0;
  std::uint16_t dirty = 0; // kChunkFlagDirty bit of Chunk::flags at capture time
};

// Snapshot of the world state a path depends on. Cheap to capture (one lookup
// per chunk in the bounding box) and cheap to validate (same lookups plus a
// compare), both O(chunks in the box).
class RegionStamp {
public:
  // Captures the stamp for a search between `from` and `to`. Returns false when
  // the box cannot be stamped (empty/out-of-bounds world, missing chunk, box
  // larger than kMaxStampChunks); such requests are simply not cached.
  bool capture(World& world, Vec3i from, Vec3i to);

  // True while every captured chunk still has its version/dirty pair and the
  // world still has the same extent and the same storage.
  bool valid(World& world) const noexcept;

  void clear() noexcept;

  std::size_t chunk_count() const noexcept {
    return chunks_.size();
  }

private:
  Vec3i size_{};
  const void* storage_ = nullptr;
  std::vector<ChunkStamp> chunks_;
};

// Fixed-capacity LRU cache of finished paths. Not thread-safe: one scheduler
// thread owns it, exactly like PathService (docs/ARCHITECTURE.md §2).
//
// Slots are scanned linearly instead of hashed: the capacity is bounded by
// design (tens of entries), so a scan over a contiguous array beats a hash
// table's indirection and needs no tombstones for LRU eviction.
class PathCache {
public:
  explicit PathCache(std::size_t capacity = kDefaultPathCacheCapacity);

  // Resizes the cache, keeping the most recently used entries. 0 disables it.
  void set_capacity(std::size_t entries);

  std::size_t capacity() const noexcept {
    return slots_.size();
  }

  std::size_t size() const noexcept {
    return size_;
  }

  bool empty() const noexcept {
    return size_ == 0;
  }

  // Returns the cached result (refreshing its LRU position) or nullptr when the
  // entry is absent. A stale entry is dropped and reports a miss. The returned
  // pointer is invalidated by the next insert()/clear()/set_capacity().
  const PathResult* find(World& world, const CacheKey& key);

  // Stores `result` under `key`, replacing an existing entry. Returns false
  // when the request is not cacheable (unstampable box, capacity 0).
  bool insert(World& world, const CacheKey& key, const PathResult& result);

  // Drops every entry. Counters are cumulative and survive.
  void clear() noexcept;

  std::size_t hits() const noexcept {
    return hits_;
  }

  std::size_t misses() const noexcept {
    return misses_;
  }

  std::size_t evictions() const noexcept {
    return evictions_;
  }

  std::size_t insertions() const noexcept {
    return insertions_;
  }

  std::size_t stale_drops() const noexcept {
    return stale_drops_;
  }

private:
  struct Slot {
    CacheKey key{};
    PathResult result{};
    RegionStamp stamp{};
    bool occupied = false;
    std::size_t prev = kNoSlot;
    std::size_t next = kNoSlot;
  };

  static constexpr std::size_t kNoSlot = static_cast<std::size_t>(-1);

  std::size_t find_slot(const CacheKey& key) const noexcept;
  std::size_t acquire(); // free slot, or the LRU tail evicted
  void unlink(std::size_t index) noexcept;
  void push_front(std::size_t index) noexcept;
  void drop(std::size_t index) noexcept;

  std::vector<Slot> slots_;
  std::size_t size_ = 0;
  std::size_t head_ = kNoSlot; // most recently used
  std::size_t tail_ = kNoSlot; // least recently used

  std::size_t hits_ = 0;
  std::size_t misses_ = 0;
  std::size_t evictions_ = 0;
  std::size_t insertions_ = 0;
  std::size_t stale_drops_ = 0;
};

} // namespace nd::path
