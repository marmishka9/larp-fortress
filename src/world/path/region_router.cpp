// src/world/path/region_router.cpp — coarse region corridor (M4-PATH-02).
//
// Zone: src/world/path/** (AGENTS.md §2).
//
// A* over the region graph (kRegionChunks^3 chunks per node) with a chebyshev
// heuristic in region units. Region edges are proven by an actual portal, so
// the region graph is a sound over-approximation of the chunk graph. Edge tests
// are the expensive part (up to 16 chunk pairs x 256 tiles per edge); they exit
// on the first portal found, which is immediate in open space and only pays the
// full scan when a boundary is walled off.

#include "region_router.hpp"

#include <cstddef>

#include "macro_router.hpp"
#include "path_cost.hpp"
#include "tile_view.hpp"

namespace nd::path {

namespace {

constexpr std::uint32_t kRegionInf = ~std::uint32_t{0};

int chebyshev(int ax, int ay, int az, int bx, int by, int bz) noexcept {
  const int dx = ax > bx ? ax - bx : bx - ax;
  const int dy = ay > by ? ay - by : by - ay;
  const int dz = az > bz ? az - bz : bz - az;
  int best = dx;
  if (dy > best) {
    best = dy;
  }
  if (dz > best) {
    best = dz;
  }
  return best;
}

// Chunk index range of region `region` on one axis, clamped to the chunk grid
// (the last region of an axis is usually partial).
void chunk_range(int region, int chunks, int& first, int& last) noexcept {
  first = region * kRegionChunks;
  last = first + kRegionChunks - 1;
  if (last > chunks - 1) {
    last = chunks - 1;
  }
}

// True when at least one chunk pair straddling the boundary of region
// (rx, ry, rz) in direction (dx, dy, dz) shares a portal.
bool region_step_portal(TileView& view, ChunkDims chunks, int rx, int ry, int rz, int dx, int dy,
                        int dz) noexcept {
  int x0 = 0;
  int x1 = 0;
  int y0 = 0;
  int y1 = 0;
  int z0 = 0;
  int z1 = 0;
  chunk_range(rx, chunks.x, x0, x1);
  chunk_range(ry, chunks.y, y0, y1);
  chunk_range(rz, chunks.z, z0, z1);

  // Only the chunks on the touched face take part; the other axes stay free.
  if (dx != 0) {
    const int fixed = dx > 0 ? x1 : x0;
    x0 = fixed;
    x1 = fixed;
  }
  if (dy != 0) {
    const int fixed = dy > 0 ? y1 : y0;
    y0 = fixed;
    y1 = fixed;
  }
  if (dz != 0) {
    const int fixed = dz > 0 ? z1 : z0;
    z0 = fixed;
    z1 = fixed;
  }

  for (int z = z0; z <= z1; ++z) {
    for (int y = y0; y <= y1; ++y) {
      for (int x = x0; x <= x1; ++x) {
        const int nx = x + dx;
        const int ny = y + dy;
        const int nz = z + dz;
        if (nx < 0 || ny < 0 || nz < 0 || nx >= chunks.x || ny >= chunks.y || nz >= chunks.z) {
          continue;
        }
        // The neighbouring chunk must belong to the region we step into.
        if (nx / kRegionChunks != rx + dx || ny / kRegionChunks != ry + dy ||
            nz / kRegionChunks != rz + dz) {
          continue;
        }
        const ChunkPos here{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                            static_cast<std::int16_t>(z)};
        if (chunk_portal(view, here, dx, dy, dz)) {
          return true;
        }
      }
    }
  }
  return false;
}

} // namespace

RegionDims region_dims(ChunkDims chunks) noexcept {
  RegionDims dims;
  if (chunks.x > 0) {
    dims.x = (chunks.x + kRegionChunks - 1) / kRegionChunks;
  }
  if (chunks.y > 0) {
    dims.y = (chunks.y + kRegionChunks - 1) / kRegionChunks;
  }
  if (chunks.z > 0) {
    dims.z = (chunks.z + kRegionChunks - 1) / kRegionChunks;
  }
  return dims;
}

bool build_region_corridor(World& world, Vec3i from, Vec3i to, std::vector<std::uint8_t>& allowed,
                           RegionDims& dims) {
  const ChunkDims chunks = chunk_dims(world.size);
  dims = region_dims(chunks);
  allowed.clear();
  if (chunks.empty() || dims.empty()) {
    return false;
  }
  const std::uint64_t count = dims.count();
  if (count < kMinRegionCount || count > kMaxMacroChunks) {
    return false;
  }
  if (!world.in_bounds(from) || !world.in_bounds(to)) {
    return false;
  }

  const int sx = from.x / Chunk::SIZE / kRegionChunks;
  const int sy = from.y / Chunk::SIZE / kRegionChunks;
  const int sz = from.z / Chunk::SIZE / kRegionChunks;
  const int gx = to.x / Chunk::SIZE / kRegionChunks;
  const int gy = to.y / Chunk::SIZE / kRegionChunks;
  const int gz = to.z / Chunk::SIZE / kRegionChunks;

  const auto index_of = [&dims](int x, int y, int z) -> std::size_t {
    return (static_cast<std::size_t>(z) * static_cast<std::size_t>(dims.y) +
            static_cast<std::size_t>(y)) *
               static_cast<std::size_t>(dims.x) +
           static_cast<std::size_t>(x);
  };

  if (sx == gx && sy == gy && sz == gz) {
    allowed.assign(static_cast<std::size_t>(count), 0);
    allowed[index_of(sx, sy, sz)] = 1;
    return true;
  }

  std::vector<std::uint32_t> g(static_cast<std::size_t>(count), kRegionInf);
  std::vector<std::int32_t> parent(static_cast<std::size_t>(count), -1);
  std::vector<std::uint8_t> closed(static_cast<std::size_t>(count), 0);
  TileView view(world);
  MinHeap heap;

  const std::size_t start_index = index_of(sx, sy, sz);
  const std::size_t goal_index = index_of(gx, gy, gz);
  const auto heuristic = [gx, gy, gz](int x, int y, int z) -> std::uint32_t {
    return static_cast<std::uint32_t>(chebyshev(x, y, z, gx, gy, gz) * kAxisStepCost);
  };

  g[start_index] = 0;
  const std::uint32_t start_estimate = heuristic(sx, sy, sz);
  heap.push(HeapEntry{start_estimate, start_estimate, 0, static_cast<std::uint64_t>(start_index)});

  bool reached = false;
  while (!heap.empty()) {
    const HeapEntry entry = heap.pop();
    const std::size_t current = static_cast<std::size_t>(entry.key);
    if (closed[current] != 0 || entry.g != g[current]) {
      continue;
    }
    closed[current] = 1;
    if (current == goal_index) {
      reached = true;
      break;
    }

    const int cz = static_cast<int>(
        current / (static_cast<std::size_t>(dims.x) * static_cast<std::size_t>(dims.y)));
    const std::size_t rem =
        current % (static_cast<std::size_t>(dims.x) * static_cast<std::size_t>(dims.y));
    const int cy = static_cast<int>(rem / static_cast<std::size_t>(dims.x));
    const int cx = static_cast<int>(rem % static_cast<std::size_t>(dims.x));

    for (int dz = -1; dz <= 1; ++dz) {
      for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
          if (dx == 0 && dy == 0 && dz == 0) {
            continue;
          }
          const int nx = cx + dx;
          const int ny = cy + dy;
          const int nz = cz + dz;
          if (nx < 0 || ny < 0 || nz < 0 || nx >= dims.x || ny >= dims.y || nz >= dims.z) {
            continue;
          }
          const std::size_t next_index = index_of(nx, ny, nz);
          if (closed[next_index] != 0) {
            continue;
          }
          if (!region_step_portal(view, chunks, cx, cy, cz, dx, dy, dz)) {
            continue;
          }
          const std::uint32_t candidate = g[current] + static_cast<std::uint32_t>(kAxisStepCost);
          if (candidate >= g[next_index]) {
            continue;
          }
          g[next_index] = candidate;
          parent[next_index] = static_cast<std::int32_t>(current);
          const std::uint32_t estimate = heuristic(nx, ny, nz);
          heap.push(HeapEntry{candidate + estimate, estimate, candidate,
                              static_cast<std::uint64_t>(next_index)});
        }
      }
    }
  }

  if (!reached) {
    return false;
  }

  allowed.assign(static_cast<std::size_t>(count), 0);
  std::int32_t cursor = static_cast<std::int32_t>(goal_index);
  while (cursor >= 0) {
    allowed[static_cast<std::size_t>(cursor)] = 1;
    cursor = parent[static_cast<std::size_t>(cursor)];
  }
  return true;
}

bool build_hierarchical_corridor(World& world, Vec3i from, Vec3i to,
                                 std::vector<std::uint8_t>& allowed, ChunkDims& dims,
                                 bool hierarchy, bool& used_regions) {
  used_regions = false;
  if (hierarchy) {
    std::vector<std::uint8_t> region_allowed;
    RegionDims regions;
    if (build_region_corridor(world, from, to, region_allowed, regions)) {
      const ChunkDims chunk_extent = chunk_dims(world.size);
      const std::uint64_t chunk_count = chunk_extent.count();
      if (chunk_count > 0 && chunk_count <= kMaxMacroChunks) {
        std::vector<std::uint8_t> gate(static_cast<std::size_t>(chunk_count), 0);
        bool inside = false;
        for (int cz = 0; cz < chunk_extent.z; ++cz) {
          for (int cy = 0; cy < chunk_extent.y; ++cy) {
            for (int cx = 0; cx < chunk_extent.x; ++cx) {
              const int rx = cx / kRegionChunks;
              const int ry = cy / kRegionChunks;
              const int rz = cz / kRegionChunks;
              const std::size_t region_index =
                  (static_cast<std::size_t>(rz) * static_cast<std::size_t>(regions.y) +
                   static_cast<std::size_t>(ry)) *
                      static_cast<std::size_t>(regions.x) +
                  static_cast<std::size_t>(rx);
              if (region_index >= region_allowed.size() || region_allowed[region_index] == 0) {
                continue;
              }
              const std::size_t chunk_index =
                  (static_cast<std::size_t>(cz) * static_cast<std::size_t>(chunk_extent.y) +
                   static_cast<std::size_t>(cy)) *
                      static_cast<std::size_t>(chunk_extent.x) +
                  static_cast<std::size_t>(cx);
              gate[chunk_index] = 1;
              inside = true;
            }
          }
        }
        if (inside && build_chunk_corridor(world, from, to, allowed, dims, gate)) {
          used_regions = true;
          return true;
        }
      }
    }
  }
  return build_chunk_corridor(world, from, to, allowed, dims);
}

} // namespace nd::path
