#pragma once

// ---------------------------------------------------------------------------
// src/world/path/path_internal.hpp — resumable search state (M4-PATH-01).
//
// Zone: src/world/path/** (AGENTS.md §2).
//
// `contracts/world.hpp` declares PathSearch as an opaque handle; this header
// is where the path module actually defines `PathSearch::Impl`. It is private
// to the module (only path_search.cpp / path_service.cpp include it) and is not
// part of the frozen contract.
//
// Data structures, in performance order:
//   * `NodeTable` — open-addressing key -> parent/g map. Sparse by design:
//     memory is proportional to visited nodes, not to World::size (a 256^3
//     world would otherwise need ~150 MB per search). No std::unordered_map
//     (docs/PERFORMANCE.md §4/§10).
//   * `MinHeap` — binary heap of (f, h, key) entries with lazy deletion; ties
//     break by h then key so a search is deterministic regardless of slicing.
//   * `ScheduleState` — shared clock/cancellation state owned by PathService;
//     searches hold a shared_ptr so a destroyed service cannot strand them.
// ---------------------------------------------------------------------------

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "contracts/world.hpp"
#include "path_cache.hpp"
#include "path_cost.hpp"
#include "tile_view.hpp"

namespace nd::path {

inline constexpr std::uint64_t kNoNode = ~std::uint64_t{0};

inline constexpr std::uint8_t kNodeClosed = 1u << 0;

struct NodeRecord {
  std::uint64_t parent = kNoNode;
  std::uint32_t g = 0;
  std::uint8_t state = 0;
};

// Open-addressing hash map with power-of-two capacity and linear probing.
class NodeTable {
public:
  NodeRecord* find(std::uint64_t key) noexcept {
    if (keys_.empty()) {
      return nullptr;
    }
    const std::size_t mask = keys_.size() - 1;
    std::size_t index = static_cast<std::size_t>(mix(key)) & mask;
    while (true) {
      const std::uint64_t stored = keys_[index];
      if (stored == kNoNode) {
        return nullptr;
      }
      if (stored == key) {
        return &records_[index];
      }
      index = (index + 1) & mask;
    }
  }

  // Caller guarantees `key` is absent (`find` returned null).
  NodeRecord& insert(std::uint64_t key) {
    if (keys_.empty()) {
      rehash(64);
    } else if ((size_ + 1) * 10 >= keys_.size() * 7) {
      rehash(keys_.size() * 2);
    }
    const std::size_t mask = keys_.size() - 1;
    std::size_t index = static_cast<std::size_t>(mix(key)) & mask;
    while (keys_[index] != kNoNode) {
      index = (index + 1) & mask;
    }
    keys_[index] = key;
    records_[index] = NodeRecord{};
    ++size_;
    return records_[index];
  }

  void clear() noexcept {
    std::fill(keys_.begin(), keys_.end(), kNoNode);
    size_ = 0;
  }

  std::size_t size() const noexcept {
    return size_;
  }

private:
  static std::uint64_t mix(std::uint64_t value) noexcept {
    value ^= value >> 33;
    value *= 0xff51afd7ed558ccdULL;
    value ^= value >> 33;
    value *= 0xc4ceb9fe1a85ec53ULL;
    value ^= value >> 33;
    return value;
  }

  void rehash(std::size_t capacity) {
    std::vector<std::uint64_t> old_keys(keys_.size(), kNoNode);
    std::vector<NodeRecord> old_records(records_.size());
    old_keys.swap(keys_);
    old_records.swap(records_);
    keys_.assign(capacity, kNoNode);
    records_.assign(capacity, NodeRecord{});
    size_ = 0;
    const std::size_t mask = capacity - 1;
    for (std::size_t i = 0; i < old_keys.size(); ++i) {
      const std::uint64_t key = old_keys[i];
      if (key == kNoNode) {
        continue;
      }
      std::size_t index = static_cast<std::size_t>(mix(key)) & mask;
      while (keys_[index] != kNoNode) {
        index = (index + 1) & mask;
      }
      keys_[index] = key;
      records_[index] = old_records[i];
      ++size_;
    }
  }

  std::vector<std::uint64_t> keys_;
  std::vector<NodeRecord> records_;
  std::size_t size_ = 0;
};

struct HeapEntry {
  std::uint32_t f = 0;
  std::uint32_t h = 0;
  std::uint32_t g = 0;
  std::uint64_t key = kNoNode;
};

// Binary min-heap with lazy deletion (duplicate/stale entries are filtered by
// the caller comparing `entry.g` with the node's current g).
class MinHeap {
public:
  bool empty() const noexcept {
    return data_.empty();
  }

  void clear() noexcept {
    data_.clear();
  }

  void push(const HeapEntry& entry) {
    data_.push_back(entry);
    sift_up(data_.size() - 1);
  }

  HeapEntry pop() noexcept {
    const HeapEntry top = data_.front();
    data_.front() = data_.back();
    data_.pop_back();
    if (!data_.empty()) {
      sift_down(0);
    }
    return top;
  }

private:
  static bool less(const HeapEntry& a, const HeapEntry& b) noexcept {
    if (a.f != b.f) {
      return a.f < b.f;
    }
    if (a.h != b.h) {
      return a.h < b.h;
    }
    return a.key < b.key;
  }

  void sift_up(std::size_t index) noexcept {
    while (index > 0) {
      const std::size_t parent = (index - 1) / 2;
      if (!less(data_[index], data_[parent])) {
        break;
      }
      std::swap(data_[index], data_[parent]);
      index = parent;
    }
  }

  void sift_down(std::size_t index) noexcept {
    const std::size_t count = data_.size();
    while (true) {
      const std::size_t left = index * 2 + 1;
      if (left >= count) {
        break;
      }
      std::size_t best = left;
      const std::size_t right = left + 1;
      if (right < count && less(data_[right], data_[left])) {
        best = right;
      }
      if (!less(data_[best], data_[index])) {
        break;
      }
      std::swap(data_[index], data_[best]);
      index = best;
    }
  }

  std::vector<HeapEntry> data_;
};

struct ChunkDims {
  int x = 0;
  int y = 0;
  int z = 0;

  bool empty() const noexcept {
    return x <= 0 || y <= 0 || z <= 0;
  }

  std::uint64_t count() const noexcept {
    return static_cast<std::uint64_t>(x) * static_cast<std::uint64_t>(y) *
           static_cast<std::uint64_t>(z);
  }
};

// Region tier extents (M4-PATH-02): one region is kRegionChunks^3 chunks, i.e.
// 64^3 tiles at the default. Regions are the coarse node set of the hierarchical
// corridor search in region_router.hpp.
struct RegionDims {
  int x = 0;
  int y = 0;
  int z = 0;

  bool empty() const noexcept {
    return x <= 0 || y <= 0 || z <= 0;
  }

  std::uint64_t count() const noexcept {
    return static_cast<std::uint64_t>(x) * static_cast<std::uint64_t>(y) *
           static_cast<std::uint64_t>(z);
  }
};

struct SearchRecord {
  PathSearchId id = kInvalidPathSearch;
  std::uint8_t priority = 0;
  std::uint32_t deadline_tick = 0;
};

// Admission-control bookkeeping shared between a PathService and every search
// it created. The service outliving a search (or vice versa) is safe.
struct ScheduleState {
  Tick now = 0;
  PathSearchId next_id = 1;
  PathSearchId last_id = kInvalidPathSearch;
  std::vector<SearchRecord> records;
  std::vector<PathSearchId> cancelled;

  // Hierarchical-corridor counters (M4-PATH-02): how many macro corridors were
  // produced by the region tier and by the flat chunk tier. Diagnostics only —
  // they never change a result.
  std::size_t region_routes = 0;
  std::size_t chunk_routes = 0;

  PathSearchId allocate(std::uint8_t priority, std::uint32_t deadline_tick) {
    PathSearchId id = next_id++;
    if (next_id == kInvalidPathSearch) {
      next_id = 1;
    }
    while (contains(id)) {
      id = next_id++;
      if (next_id == kInvalidPathSearch) {
        next_id = 1;
      }
    }
    last_id = id;
    records.push_back(SearchRecord{id, priority, deadline_tick});
    return id;
  }

  bool contains(PathSearchId id) const noexcept {
    for (const SearchRecord& record : records) {
      if (record.id == id) {
        return true;
      }
    }
    return false;
  }

  bool is_cancelled(PathSearchId id) const noexcept {
    for (PathSearchId candidate : cancelled) {
      if (candidate == id) {
        return true;
      }
    }
    return false;
  }

  void cancel(PathSearchId id) {
    if (!contains(id) || is_cancelled(id)) {
      return;
    }
    cancelled.push_back(id);
  }

  void erase(PathSearchId id) noexcept {
    for (std::size_t i = 0; i < records.size(); ++i) {
      if (records[i].id == id) {
        records[i] = records.back();
        records.pop_back();
        break;
      }
    }
    for (std::size_t i = 0; i < cancelled.size(); ++i) {
      if (cancelled[i] == id) {
        cancelled[i] = cancelled.back();
        cancelled.pop_back();
        break;
      }
    }
  }

  const SearchRecord* find(PathSearchId id) const noexcept {
    for (const SearchRecord& record : records) {
      if (record.id == id) {
        return &record;
      }
    }
    return nullptr;
  }
};

} // namespace nd::path

namespace nd {

// The module-private definition of the contract's opaque search state.
struct PathSearch::Impl {
  explicit Impl(World& world_ref) : world(&world_ref), view(world_ref) {}

  ~Impl() {
    if (schedule != nullptr) {
      schedule->erase(request.search_id);
    }
  }

  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;

  World* world = nullptr;
  path::TileView view;
  PathRequest request{};
  std::shared_ptr<path::ScheduleState> schedule;

  // Path cache (M4-PATH-02). The cache object is shared with the owning
  // PathService so a search that outlives the service still stores safely.
  std::shared_ptr<path::PathCache> cache;
  path::CacheKey cache_key{};
  PathResult cached{};
  bool prepopulated = false; // create() already served this search from the cache
  bool cache_stored = false; // the finished result is already stored
  bool aborted = false;      // cancelled/expired: not a cacheable outcome
  bool hierarchical = true;  // region tier enabled for the macro corridor

  path::NodeTable nodes;
  path::MinHeap open;

  // Macro tier: the set of chunks a chunk-level route passes through.
  std::vector<std::uint8_t> chunk_allowed;
  path::ChunkDims chunk_dims{};
  bool restricted = false;
  bool unrestricted_retry_done = false;

  Vec3i start{};
  Vec3i goal{};
  std::uint32_t size_x = 0;
  std::uint32_t size_y = 0;
  std::uint64_t start_key = path::kNoNode;
  std::uint64_t goal_key = path::kNoNode;

  bool started = false;
  bool finished = false;
  bool found = false;
  std::uint32_t cost = 0;
  std::vector<Vec3i> points;
};

} // namespace nd
