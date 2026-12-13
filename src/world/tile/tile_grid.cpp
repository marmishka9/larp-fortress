// src/world/tile/tile_grid.cpp — chunk storage and LRU residency for the world
// (M3-TILE-01, M3-CHUNK-02).
//
// Zone: src/world/tile/** (AGENTS.md §2).

#include "tile_grid.hpp"

namespace nd {

namespace {

// Shared fallback for out-of-bounds access. The contract exposes references
// and has no error channel, so a stale-but-valid Tile is safer than a crash.
Tile& fallback_tile() noexcept {
  static Tile tile{};
  return tile;
}

const Tile& fallback_tile_const() noexcept {
  static const Tile tile{};
  return tile;
}

} // namespace

void TileGrid::reset(Vec3i size) {
  size_ = size;
  chunks_x_ = static_cast<std::uint16_t>(chunk_dim(size.x));
  chunks_y_ = static_cast<std::uint16_t>(chunk_dim(size.y));
  chunks_z_ = static_cast<std::uint16_t>(chunk_dim(size.z));

  const std::size_t count = static_cast<std::size_t>(chunks_x_) *
                            static_cast<std::size_t>(chunks_y_) *
                            static_cast<std::size_t>(chunks_z_);
  // Slots are logical (cheap); payloads are materialised lazily on access.
  slots_.clear();
  slots_.resize(count);

  head_ = kNoSlot;
  tail_ = kNoSlot;
  resident_count_ = 0;
  loads_ = 0;
  evictions_ = 0;
  // resident_limit_ is a policy setting and survives a reset.
}

bool TileGrid::matches(Vec3i size) const noexcept {
  if (size_.x != size.x || size_.y != size.y || size_.z != size.z) {
    return false;
  }
  const std::size_t expected = static_cast<std::size_t>(chunk_dim(size.x)) *
                               static_cast<std::size_t>(chunk_dim(size.y)) *
                               static_cast<std::size_t>(chunk_dim(size.z));
  return slots_.size() == expected;
}

bool TileGrid::in_bounds(Vec3i p) const noexcept {
  return p.x >= 0 && p.y >= 0 && p.z >= 0 && p.x < size_.x && p.y < size_.y && p.z < size_.z;
}

Tile& TileGrid::at(Vec3i p) {
  if (!in_bounds(p)) {
    return fallback_tile();
  }
  Chunk* c = chunk(chunk_pos_of(p));
  if (c == nullptr) {
    return fallback_tile();
  }
  return c->tiles[local_index(p)];
}

const Tile& TileGrid::at(Vec3i p) const {
  if (!in_bounds(p)) {
    return fallback_tile_const();
  }
  const Chunk* c = chunk(chunk_pos_of(p));
  if (c == nullptr) {
    return fallback_tile_const();
  }
  return c->tiles[local_index(p)];
}

Chunk* TileGrid::chunk(ChunkPos p) {
  if (p.x < 0 || p.y < 0 || p.z < 0) {
    return nullptr;
  }
  if (p.x >= chunks_x_ || p.y >= chunks_y_ || p.z >= chunks_z_) {
    return nullptr;
  }

  const std::size_t idx = chunk_index(p);
  Slot& slot = slots_[idx];

  if (slot.resident != nullptr) {
    touch(idx); // refresh LRU position; hit path stays allocation-free
    return slot.resident.get();
  }

  if (resident_limit_ != 0) {
    while (resident_count_ >= resident_limit_ && tail_ != kNoSlot) {
      evict(tail_);
    }
  }

  if (slot.spill != nullptr) {
    slot.resident = std::move(slot.spill); // rehydrate a dirty chunk
  } else {
    slot.resident = std::make_unique<Chunk>(); // default room-temperature chunk
  }
  link_front(idx);
  ++resident_count_;
  ++loads_;
  return slot.resident.get();
}

const Chunk* TileGrid::chunk(ChunkPos p) const noexcept {
  if (p.x < 0 || p.y < 0 || p.z < 0) {
    return nullptr;
  }
  if (p.x >= chunks_x_ || p.y >= chunks_y_ || p.z >= chunks_z_) {
    return nullptr;
  }
  return slots_[chunk_index(p)].resident.get();
}

ChunkPos TileGrid::chunk_pos_of(Vec3i p) const noexcept {
  ChunkPos cp;
  // Callers pass in-bounds (non-negative) coordinates; tile indices are
  // 0-based so integer division is floor division here.
  cp.x = static_cast<std::int16_t>(p.x / Chunk::SIZE);
  cp.y = static_cast<std::int16_t>(p.y / Chunk::SIZE);
  cp.z = static_cast<std::int16_t>(p.z / Chunk::SIZE);
  return cp;
}

void TileGrid::mark_dirty(Vec3i p) {
  if (!in_bounds(p)) {
    return;
  }
  Chunk* c = chunk(chunk_pos_of(p));
  if (c != nullptr) {
    c->flags |= kChunkFlagDirty;
  }
}

std::size_t TileGrid::tile_count() const noexcept {
  return slots_.size() * static_cast<std::size_t>(Chunk::TILE_COUNT);
}

// --- Residency / streaming (M3-CHUNK-02) ------------------------------------

void TileGrid::set_resident_limit(std::size_t max_chunks) noexcept {
  resident_limit_ = max_chunks;
  if (resident_limit_ == 0) {
    return; // unlimited
  }
  while (resident_count_ > resident_limit_ && tail_ != kNoSlot) {
    evict(tail_);
  }
}

void TileGrid::set_memory_budget(std::size_t bytes) noexcept {
  if (bytes == 0) {
    set_resident_limit(0);
    return;
  }
  std::size_t limit = bytes / kResidentChunkBytes;
  if (limit == 0) {
    limit = 1; // a non-zero budget always keeps at least one chunk hot
  }
  set_resident_limit(limit);
}

std::size_t TileGrid::resident_bytes() const noexcept {
  return resident_count_ * kResidentChunkBytes;
}

bool TileGrid::is_resident(ChunkPos p) const noexcept {
  if (p.x < 0 || p.y < 0 || p.z < 0) {
    return false;
  }
  if (p.x >= chunks_x_ || p.y >= chunks_y_ || p.z >= chunks_z_) {
    return false;
  }
  return slots_[chunk_index(p)].resident != nullptr;
}

bool TileGrid::keeps_state(const Chunk& c) noexcept {
  // Any flag (dirty/sleeping/has_entities), a bumped version or a non-empty
  // active set means the default regenerate-from-scratch path would lose data.
  return c.flags != 0 || c.version != 0 || !c.fluid_active.empty() || !c.temp_active.empty() ||
         !c.gas_active.empty();
}

void TileGrid::link_front(std::size_t idx) noexcept {
  Slot& slot = slots_[idx];
  slot.prev = kNoSlot;
  slot.next = head_;
  if (head_ != kNoSlot) {
    slots_[head_].prev = idx;
  } else {
    tail_ = idx;
  }
  head_ = idx;
}

void TileGrid::unlink(std::size_t idx) noexcept {
  Slot& slot = slots_[idx];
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

void TileGrid::touch(std::size_t idx) noexcept {
  if (idx == head_) {
    return; // already most recently used
  }
  unlink(idx);
  link_front(idx);
}

void TileGrid::evict(std::size_t idx) noexcept {
  Slot& slot = slots_[idx];
  if (slot.resident != nullptr) {
    if (keeps_state(*slot.resident)) {
      slot.spill = std::move(slot.resident); // flush dirty/active chunk
    } else {
      slot.resident.reset(); // clean chunk reloads as default
    }
  }
  unlink(idx);
  if (resident_count_ > 0) {
    --resident_count_;
  }
  ++evictions_;
}

std::size_t TileGrid::chunk_index(ChunkPos p) const noexcept {
  return (static_cast<std::size_t>(p.z) * static_cast<std::size_t>(chunks_y_) +
          static_cast<std::size_t>(p.y)) *
             static_cast<std::size_t>(chunks_x_) +
         static_cast<std::size_t>(p.x);
}

std::size_t TileGrid::chunk_dim(std::int16_t extent) noexcept {
  if (extent <= 0) {
    return 0;
  }
  return (static_cast<std::size_t>(extent) + Chunk::SIZE - 1) / Chunk::SIZE;
}

std::uint16_t local_index(Vec3i p) noexcept {
  const int lx = p.x % Chunk::SIZE;
  const int ly = p.y % Chunk::SIZE;
  const int lz = p.z % Chunk::SIZE;
  return static_cast<std::uint16_t>((lz * Chunk::SIZE + ly) * Chunk::SIZE + lx);
}

std::vector<std::uint16_t>& active_list(Chunk& c, ActiveSet set) noexcept {
  switch (set) {
  case ActiveSet::Fluid:
    return c.fluid_active;
  case ActiveSet::Temperature:
    return c.temp_active;
  case ActiveSet::Gas:
    return c.gas_active;
  }
  return c.fluid_active;
}

const std::vector<std::uint16_t>& active_list(const Chunk& c, ActiveSet set) noexcept {
  switch (set) {
  case ActiveSet::Fluid:
    return c.fluid_active;
  case ActiveSet::Temperature:
    return c.temp_active;
  case ActiveSet::Gas:
    return c.gas_active;
  }
  return c.fluid_active;
}

bool activate(Chunk& c, ActiveSet set, std::uint16_t local) {
  if (local >= Chunk::TILE_COUNT) {
    return false;
  }
  std::vector<std::uint16_t>& list = active_list(c, set);
  for (std::uint16_t value : list) {
    if (value == local) {
      return false;
    }
  }
  list.push_back(local);
  return true;
}

void clear_active(Chunk& c, ActiveSet set) noexcept {
  active_list(c, set).clear();
}

bool is_active(const Chunk& c, ActiveSet set, std::uint16_t local) noexcept {
  const std::vector<std::uint16_t>& list = active_list(c, set);
  for (std::uint16_t value : list) {
    if (value == local) {
      return true;
    }
  }
  return false;
}

} // namespace nd
