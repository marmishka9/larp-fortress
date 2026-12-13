// src/world/path/path_cache.cpp — bounded LRU cache and stamp validation
// (M4-PATH-02).
//
// Zone: src/world/path/** (AGENTS.md §2).
//
// See path_cache.hpp for the semantics. The interesting part here is the
// invalidation stamp: `World` has no version counter, `Chunk::version` and the
// `kChunkFlagDirty` bit are the only tile-level change signals the frozen
// contract exposes, so a stamp is exactly those two values for every chunk that
// covers the search bounding box.

#include "path_cache.hpp"

#include <cstddef>
#include <utility>

namespace nd::path {

namespace {

// Chunk extent for one tile axis; 0 means "empty world".
int chunk_axis(int extent) noexcept {
  if (extent <= 0) {
    return 0;
  }
  return (extent + Chunk::SIZE - 1) / Chunk::SIZE;
}

// Chunk range touched by the tile range [a, b], expanded by one chunk so a wall
// built right next to the path also invalidates the entry.
void chunk_span(int a, int b, int chunks, int& first, int& last) noexcept {
  const int low = a < b ? a : b;
  const int high = a < b ? b : a;
  first = low / Chunk::SIZE - 1;
  last = high / Chunk::SIZE + 1;
  if (first < 0) {
    first = 0;
  }
  if (last > chunks - 1) {
    last = chunks - 1;
  }
}

} // namespace

bool RegionStamp::capture(World& world, Vec3i from, Vec3i to) {
  chunks_.clear();
  size_ = world.size;
  storage_ = nullptr;

  const int chunks_x = chunk_axis(world.size.x);
  const int chunks_y = chunk_axis(world.size.y);
  const int chunks_z = chunk_axis(world.size.z);
  if (chunks_x <= 0 || chunks_y <= 0 || chunks_z <= 0) {
    return false;
  }
  if (!world.in_bounds(from) || !world.in_bounds(to)) {
    return false;
  }

  int x0 = 0;
  int x1 = 0;
  int y0 = 0;
  int y1 = 0;
  int z0 = 0;
  int z1 = 0;
  chunk_span(from.x, to.x, chunks_x, x0, x1);
  chunk_span(from.y, to.y, chunks_y, y0, y1);
  chunk_span(from.z, to.z, chunks_z, z0, z1);
  if (x0 > x1 || y0 > y1 || z0 > z1) {
    return false;
  }

  const std::size_t count = static_cast<std::size_t>(x1 - x0 + 1) *
                            static_cast<std::size_t>(y1 - y0 + 1) *
                            static_cast<std::size_t>(z1 - z0 + 1);
  if (count > kMaxStampChunks) {
    return false; // validating this box would cost more than re-planning
  }
  chunks_.reserve(count);

  for (int z = z0; z <= z1; ++z) {
    for (int y = y0; y <= y1; ++y) {
      for (int x = x0; x <= x1; ++x) {
        const ChunkPos pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                           static_cast<std::int16_t>(z)};
        const Chunk* chunk = world.chunk(pos);
        if (chunk == nullptr) {
          chunks_.clear();
          return false;
        }
        chunks_.push_back(ChunkStamp{pos, chunk->version,
                                     static_cast<std::uint16_t>(chunk->flags & kChunkFlagDirty)});
      }
    }
  }

  // `world.chunk()` may allocate storage on first use, so the storage pointer is
  // taken after the lookups above.
  storage_ = static_cast<const void*>(world.impl);
  return true;
}

bool RegionStamp::valid(World& world) const noexcept {
  if (world.size.x != size_.x || world.size.y != size_.y || world.size.z != size_.z) {
    return false; // resized world: tile coordinates mean something else now
  }
  if (static_cast<const void*>(world.impl) != storage_) {
    return false; // different storage: versions are not comparable
  }
  for (const ChunkStamp& stamp : chunks_) {
    const Chunk* chunk = world.chunk(stamp.pos);
    if (chunk == nullptr) {
      return false;
    }
    if (chunk->version != stamp.version) {
      return false;
    }
    if (static_cast<std::uint16_t>(chunk->flags & kChunkFlagDirty) != stamp.dirty) {
      return false;
    }
  }
  return true;
}

void RegionStamp::clear() noexcept {
  chunks_.clear();
  size_ = Vec3i{};
  storage_ = nullptr;
}

PathCache::PathCache(std::size_t capacity) {
  set_capacity(capacity);
}

void PathCache::set_capacity(std::size_t entries) {
  if (entries == slots_.size()) {
    return;
  }

  // Rebuild in LRU order, most recently used first, so shrinking the cache keeps
  // the entries a caller is most likely to ask for again.
  std::vector<Slot> keep;
  keep.reserve(size_);
  for (std::size_t index = head_; index != kNoSlot;) {
    const std::size_t next = slots_[index].next;
    keep.push_back(std::move(slots_[index]));
    index = next;
  }

  slots_.assign(entries, Slot{});
  size_ = 0;
  head_ = kNoSlot;
  tail_ = kNoSlot;
  for (Slot& slot : keep) {
    if (size_ >= slots_.size()) {
      break;
    }
    slot.prev = kNoSlot;
    slot.next = kNoSlot;
    slot.occupied = true;
    slots_[size_] = std::move(slot);
    push_front(size_);
    ++size_;
  }
}

const PathResult* PathCache::find(World& world, const CacheKey& key) {
  if (slots_.empty()) {
    ++misses_;
    return nullptr;
  }
  const std::size_t index = find_slot(key);
  if (index == kNoSlot) {
    ++misses_;
    return nullptr;
  }
  if (!slots_[index].stamp.valid(world)) {
    drop(index);
    ++stale_drops_;
    ++misses_;
    return nullptr;
  }
  unlink(index);
  push_front(index);
  ++hits_;
  return &slots_[index].result;
}

bool PathCache::insert(World& world, const CacheKey& key, const PathResult& result) {
  if (slots_.empty()) {
    return false;
  }
  RegionStamp stamp;
  if (!stamp.capture(world, key.from, key.to)) {
    return false;
  }

  std::size_t index = find_slot(key);
  if (index != kNoSlot) {
    unlink(index);
  } else {
    index = acquire();
    // acquire() returns either a free slot (nothing was counted yet) or the
    // evicted tail (drop() already decremented the size); both end up right
    // once the fresh entry is counted here.
    ++size_;
  }

  Slot& slot = slots_[index];
  slot.key = key;
  slot.result = result;
  slot.stamp = std::move(stamp);
  slot.occupied = true;
  slot.prev = kNoSlot;
  slot.next = kNoSlot;
  push_front(index);
  ++insertions_;
  return true;
}

void PathCache::clear() noexcept {
  for (Slot& slot : slots_) {
    slot = Slot{};
  }
  size_ = 0;
  head_ = kNoSlot;
  tail_ = kNoSlot;
}

std::size_t PathCache::find_slot(const CacheKey& key) const noexcept {
  for (std::size_t i = 0; i < slots_.size(); ++i) {
    if (slots_[i].occupied && slots_[i].key == key) {
      return i;
    }
  }
  return kNoSlot;
}

std::size_t PathCache::acquire() {
  for (std::size_t i = 0; i < slots_.size(); ++i) {
    if (!slots_[i].occupied) {
      return i;
    }
  }
  const std::size_t victim = tail_;
  drop(victim);
  ++evictions_;
  return victim;
}

void PathCache::unlink(std::size_t index) noexcept {
  Slot& slot = slots_[index];
  if (slot.prev != kNoSlot) {
    slots_[slot.prev].next = slot.next;
  } else {
    head_ = slot.next;
  }
  if (slot.next != kNoSlot) {
    slots_[slot.next].prev = slot.prev;
  } else {
    tail_ = slot.prev;
  }
  slot.prev = kNoSlot;
  slot.next = kNoSlot;
}

void PathCache::push_front(std::size_t index) noexcept {
  Slot& slot = slots_[index];
  slot.prev = kNoSlot;
  slot.next = head_;
  if (head_ != kNoSlot) {
    slots_[head_].prev = index;
  }
  head_ = index;
  if (tail_ == kNoSlot) {
    tail_ = index;
  }
}

void PathCache::drop(std::size_t index) noexcept {
  if (index == kNoSlot || index >= slots_.size() || !slots_[index].occupied) {
    return;
  }
  unlink(index);
  slots_[index] = Slot{};
  --size_;
}

} // namespace nd::path
