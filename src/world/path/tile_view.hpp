#pragma once

// ---------------------------------------------------------------------------
// src/world/path/tile_view.hpp — cached tile access for path searches
// (M4-PATH-01).
//
// Zone: src/world/path/** (AGENTS.md §2).
//
// Path expansion touches the same 16^3 chunk for most of a node's 26
// neighbours, then crosses into an adjacent chunk at the seams. Going through
// `World::at()` every time re-validates the grid and re-derives the chunk on
// every call, which is measurable in Debug builds and in the 6 ms tick budget
// (docs/PERFORMANCE.md §2). `TileView` keeps a tiny direct-mapped chunk cache
// and indexes `Chunk::tiles` itself; the chunk pointer still comes from the
// public `World::chunk()` accessor.
//
// The view borrows the world: it must not outlive it, and the world extent
// must not change while a search is in flight. It is not thread-safe by
// design — one search owns one view.
// ---------------------------------------------------------------------------

#include <array>
#include <cstdint>

#include "contracts/world.hpp"

namespace nd::path {

class TileView {
public:
  explicit TileView(World& world) noexcept : world_(world), size_(world.size) {}

  bool in_bounds(int x, int y, int z) const noexcept {
    return x >= 0 && y >= 0 && z >= 0 && x < size_.x && y < size_.y && z < size_.z;
  }

  Vec3i size() const noexcept {
    return size_;
  }

  // Coordinates must be in bounds (callers check `in_bounds` first). A null
  // chunk (only possible for an in-bounds coordinate in a mis-sized world)
  // yields the shared fallback tile instead of dereferencing null.
  const Tile& tile(int x, int y, int z) noexcept {
    const int cx = x / Chunk::SIZE;
    const int cy = y / Chunk::SIZE;
    const int cz = z / Chunk::SIZE;

    for (const CacheEntry& entry : cache_) {
      if (entry.chunk != nullptr && entry.cx == cx && entry.cy == cy && entry.cz == cz) {
        return entry.chunk->tiles[local_index(x, y, z)];
      }
    }

    const std::size_t slot =
        static_cast<std::size_t>(cx * 7 + cy * 13 + cz * 23) & (kCacheSize - 1);
    CacheEntry& entry = cache_[slot];
    entry.cx = cx;
    entry.cy = cy;
    entry.cz = cz;
    entry.chunk = world_.chunk(ChunkPos{static_cast<std::int16_t>(cx),
                                        static_cast<std::int16_t>(cy),
                                        static_cast<std::int16_t>(cz)});
    if (entry.chunk == nullptr) {
      entry.cx = -1;
      entry.cy = -1;
      entry.cz = -1;
      return fallback_tile();
    }
    return entry.chunk->tiles[local_index(x, y, z)];
  }

private:
  static constexpr std::size_t kCacheSize = 4;

  struct CacheEntry {
    int cx = -1;
    int cy = -1;
    int cz = -1;
    Chunk* chunk = nullptr;
  };

  static std::uint16_t local_index(int x, int y, int z) noexcept {
    const int lx = x % Chunk::SIZE;
    const int ly = y % Chunk::SIZE;
    const int lz = z % Chunk::SIZE;
    return static_cast<std::uint16_t>((lz * Chunk::SIZE + ly) * Chunk::SIZE + lx);
  }

  static const Tile& fallback_tile() noexcept {
    static const Tile tile{};
    return tile;
  }

  World& world_;
  Vec3i size_{};
  std::array<CacheEntry, kCacheSize> cache_{};
};

} // namespace nd::path
