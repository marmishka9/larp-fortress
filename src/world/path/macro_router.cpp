// src/world/path/macro_router.cpp — chunk-level corridor (M4-PATH-01, gate for
// the region tier added by M4-PATH-02).
//
// Zone: src/world/path/** (AGENTS.md §2).

#include "macro_router.hpp"

#include <cstddef>

#include "path_cost.hpp"
#include "tile_view.hpp"

namespace nd::path {

namespace {

constexpr std::uint32_t kMacroInf = ~std::uint32_t{0};

int chebyshev(ChunkPos a, ChunkPos b) noexcept {
  const int dx = a.x > b.x ? a.x - b.x : b.x - a.x;
  const int dy = a.y > b.y ? a.y - b.y : b.y - a.y;
  const int dz = a.z > b.z ? a.z - b.z : b.z - a.z;
  int best = dx;
  if (dy > best) {
    best = dy;
  }
  if (dz > best) {
    best = dz;
  }
  return best;
}

// The A* body shared by both public overloads. `gate` is null (or empty) for the
// flat tier; otherwise it is one byte per chunk over `dims`.
bool chunk_corridor_impl(World& world, Vec3i from, Vec3i to, std::vector<std::uint8_t>& allowed,
                         ChunkDims& dims, const std::vector<std::uint8_t>* gate) {
  dims = chunk_dims(world.size);
  allowed.clear();
  if (dims.empty()) {
    return false;
  }
  const std::uint64_t count = dims.count();
  if (count == 0 || count > kMaxMacroChunks) {
    return false;
  }
  if (gate != nullptr && gate->size() != static_cast<std::size_t>(count)) {
    return false;
  }
  if (!world.in_bounds(from) || !world.in_bounds(to)) {
    return false;
  }

  const ChunkPos start{static_cast<std::int16_t>(from.x / Chunk::SIZE),
                       static_cast<std::int16_t>(from.y / Chunk::SIZE),
                       static_cast<std::int16_t>(from.z / Chunk::SIZE)};
  const ChunkPos goal{static_cast<std::int16_t>(to.x / Chunk::SIZE),
                      static_cast<std::int16_t>(to.y / Chunk::SIZE),
                      static_cast<std::int16_t>(to.z / Chunk::SIZE)};

  const auto index_of = [&dims](ChunkPos p) -> std::size_t {
    return (static_cast<std::size_t>(p.z) * static_cast<std::size_t>(dims.y) +
            static_cast<std::size_t>(p.y)) *
               static_cast<std::size_t>(dims.x) +
           static_cast<std::size_t>(p.x);
  };

  if (start.x == goal.x && start.y == goal.y && start.z == goal.z) {
    allowed.assign(static_cast<std::size_t>(count), 0);
    allowed[index_of(start)] = 1;
    return true;
  }

  std::vector<std::uint32_t> g(static_cast<std::size_t>(count), kMacroInf);
  std::vector<std::int32_t> parent(static_cast<std::size_t>(count), -1);
  std::vector<std::uint8_t> closed(static_cast<std::size_t>(count), 0);
  MinHeap heap;
  TileView view(world);

  const std::size_t start_index = index_of(start);
  const std::size_t goal_index = index_of(goal);
  const auto heuristic = [&goal](ChunkPos p) -> std::uint32_t {
    return static_cast<std::uint32_t>(chebyshev(p, goal) * kAxisStepCost);
  };
  g[start_index] = 0;
  heap.push(
      HeapEntry{heuristic(start), heuristic(start), 0, static_cast<std::uint64_t>(start_index)});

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
    const ChunkPos here{static_cast<std::int16_t>(cx), static_cast<std::int16_t>(cy),
                        static_cast<std::int16_t>(cz)};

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
          const ChunkPos next{static_cast<std::int16_t>(nx), static_cast<std::int16_t>(ny),
                              static_cast<std::int16_t>(nz)};
          const std::size_t next_index = index_of(next);
          if (closed[next_index] != 0) {
            continue;
          }
          if (gate != nullptr && (*gate)[next_index] == 0) {
            continue;
          }
          if (!chunk_portal(view, here, dx, dy, dz)) {
            continue;
          }
          const std::uint32_t candidate = g[current] + static_cast<std::uint32_t>(kAxisStepCost);
          if (candidate >= g[next_index]) {
            continue;
          }
          g[next_index] = candidate;
          parent[next_index] = static_cast<std::int32_t>(current);
          const std::uint32_t estimate = heuristic(next);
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

} // namespace

bool chunk_portal(TileView& view, ChunkPos a, int dx, int dy, int dz) {
  int x0 = 0;
  int x1 = Chunk::SIZE - 1;
  if (dx > 0) {
    x0 = Chunk::SIZE - 1;
    x1 = Chunk::SIZE - 1;
  } else if (dx < 0) {
    x0 = 0;
    x1 = 0;
  }

  int y0 = 0;
  int y1 = Chunk::SIZE - 1;
  if (dy > 0) {
    y0 = Chunk::SIZE - 1;
    y1 = Chunk::SIZE - 1;
  } else if (dy < 0) {
    y0 = 0;
    y1 = 0;
  }

  int z0 = 0;
  int z1 = Chunk::SIZE - 1;
  if (dz > 0) {
    z0 = Chunk::SIZE - 1;
    z1 = Chunk::SIZE - 1;
  } else if (dz < 0) {
    z0 = 0;
    z1 = 0;
  }

  const int origin_x = static_cast<int>(a.x) * Chunk::SIZE;
  const int origin_y = static_cast<int>(a.y) * Chunk::SIZE;
  const int origin_z = static_cast<int>(a.z) * Chunk::SIZE;

  for (int z = z0; z <= z1; ++z) {
    for (int y = y0; y <= y1; ++y) {
      for (int x = x0; x <= x1; ++x) {
        const int ax = origin_x + x;
        const int ay = origin_y + y;
        const int az = origin_z + z;
        const int bx = ax + dx;
        const int by = ay + dy;
        const int bz = az + dz;
        if (!view.in_bounds(ax, ay, az) || !view.in_bounds(bx, by, bz)) {
          continue;
        }
        if (!passable(view.tile(ax, ay, az))) {
          continue;
        }
        if (passable(view.tile(bx, by, bz))) {
          return true;
        }
      }
    }
  }
  return false;
}

ChunkDims chunk_dims(Vec3i size) noexcept {
  ChunkDims dims;
  if (size.x > 0) {
    dims.x = (static_cast<int>(size.x) + Chunk::SIZE - 1) / Chunk::SIZE;
  }
  if (size.y > 0) {
    dims.y = (static_cast<int>(size.y) + Chunk::SIZE - 1) / Chunk::SIZE;
  }
  if (size.z > 0) {
    dims.z = (static_cast<int>(size.z) + Chunk::SIZE - 1) / Chunk::SIZE;
  }
  return dims;
}

bool build_chunk_corridor(World& world, Vec3i from, Vec3i to, std::vector<std::uint8_t>& allowed,
                          ChunkDims& dims) {
  return chunk_corridor_impl(world, from, to, allowed, dims, nullptr);
}

bool build_chunk_corridor(World& world, Vec3i from, Vec3i to, std::vector<std::uint8_t>& allowed,
                          ChunkDims& dims, const std::vector<std::uint8_t>& gate) {
  return chunk_corridor_impl(world, from, to, allowed, dims, &gate);
}

} // namespace nd::path
