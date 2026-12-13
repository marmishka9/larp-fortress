// src/world/path/path_search.cpp — resumable 3D A* (M4-PATH-01).
//
// Zone: src/world/path/** (AGENTS.md §2).
//
// Algorithm (docs/ARCHITECTURE.md §7):
//   * tile-level A* over the 26-neighbourhood, integer octile costs
//     (axis 10, diagonal 14) plus per-tile modifiers from path_cost.hpp;
//   * admissible 3D octile heuristic, so the first time the goal is popped the
//     path is optimal within the explored region;
//   * expansion is time-sliced by `step(budget_nodes)`; open set, parent links
//     and costs survive between ticks, so a partial search resumes instead of
//     restarting;
//   * a chunk-level macro route (macro_router.hpp) narrows the chunk set the
//     local search may enter. If the restricted pass exhausts, the search
//     restarts unrestricted once — correctness does not depend on the guide.
//
// Admission control: `deadline_tick` and explicit cancellation are observed on
// every step() through the shared ScheduleState owned by PathService; priority
// is scheduler metadata and never changes the produced path.
//
// The implementation lives here, not in src/world/world.cpp: the world module
// keeps World/SpatialIndex, and the contract's PathSearch methods are linked
// in through the `world_path` target.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/world.hpp"
#include "path_internal.hpp"
#include "region_router.hpp"

namespace nd {
namespace {

constexpr std::uint32_t kHeuristicAxis = static_cast<std::uint32_t>(path::kMinAxisStepCost);
constexpr std::uint32_t kHeuristicDiagonal = static_cast<std::uint32_t>(path::kMinDiagonalStepCost);

// Exact cost in an empty 26-neighbourhood at the cheapest tile modifiers: the
// three sorted axis deltas are covered by d1 diagonal steps and (d2 - d1) axis
// steps. Using the cheapest possible step keeps the estimate admissible for
// every tile type (roads are cheaper, ramps/doors/water/danger are costlier)
// and consistent with the 8/12 lower bound on any single step.
std::uint32_t octile3(int dx, int dy, int dz) noexcept {
  if (dx < 0) {
    dx = -dx;
  }
  if (dy < 0) {
    dy = -dy;
  }
  if (dz < 0) {
    dz = -dz;
  }
  int low = dx;
  int high = dx;
  const int values[2] = {dy, dz};
  for (const int value : values) {
    if (value < low) {
      low = value;
    }
    if (value > high) {
      high = value;
    }
  }
  const int middle = dy + dz + dx - low - high; // sum of all three minus min/max
  return kHeuristicDiagonal * static_cast<std::uint32_t>(middle) +
         kHeuristicAxis * static_cast<std::uint32_t>(high - middle);
}

Vec3i position_of(const PathSearch::Impl& search, std::uint64_t key) noexcept {
  const std::uint32_t x = static_cast<std::uint32_t>(key % search.size_x);
  const std::uint64_t rest = key / search.size_x;
  const std::uint32_t y = static_cast<std::uint32_t>(rest % search.size_y);
  const std::uint32_t z = static_cast<std::uint32_t>(rest / search.size_y);
  return Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
               static_cast<std::int16_t>(z)};
}

PathResult make_result(const PathSearch::Impl& search, PathSearchId id) {
  PathResult result;
  result.search_id = id;
  result.found = search.found;
  result.cost = search.cost;
  result.points = search.points;
  result.partial = false;
  return result;
}

void finish_failure(PathSearch::Impl& search) {
  search.finished = true;
  search.found = false;
  search.cost = 0;
  search.points.clear();
}

bool is_expired(const PathSearch::Impl& search) noexcept {
  if (search.schedule == nullptr) {
    return false;
  }
  if (search.schedule->is_cancelled(search.request.search_id)) {
    return true;
  }
  const std::uint32_t deadline = search.request.deadline_tick;
  return deadline != 0 && search.schedule->now > static_cast<Tick>(deadline);
}

bool reconstruct(PathSearch::Impl& search) {
  std::vector<Vec3i> reversed;
  std::uint64_t key = search.goal_key;
  while (key != search.start_key) {
    const path::NodeRecord* node = search.nodes.find(key);
    if (node == nullptr || node->parent == path::kNoNode) {
      return false;
    }
    reversed.push_back(position_of(search, key));
    key = node->parent;
  }
  search.points.assign(reversed.rbegin(), reversed.rend());
  return true;
}

void arm_start(PathSearch::Impl& search) {
  path::NodeRecord& node = search.nodes.insert(search.start_key);
  node.g = 0;
  node.parent = path::kNoNode;
  const std::uint32_t estimate =
      octile3(search.start.x - search.goal.x, search.start.y - search.goal.y,
              search.start.z - search.goal.z);
  search.open.push(path::HeapEntry{estimate, estimate, 0, search.start_key});
}

void begin_search(PathSearch& self) {
  PathSearch::Impl& search = *self.impl;
  search.started = true;

  const Vec3i size = search.world->size;
  if (size.x <= 0 || size.y <= 0 || size.z <= 0) {
    finish_failure(search);
    self.done = true;
    return;
  }
  search.size_x = static_cast<std::uint32_t>(size.x);
  search.size_y = static_cast<std::uint32_t>(size.y);
  search.start = search.request.from;
  search.goal = search.request.to;

  if (!search.view.in_bounds(search.start.x, search.start.y, search.start.z) ||
      !search.view.in_bounds(search.goal.x, search.goal.y, search.goal.z)) {
    finish_failure(search);
    self.done = true;
    return;
  }

  const auto key_of = [&search](Vec3i p) -> std::uint64_t {
    return (static_cast<std::uint64_t>(p.z) * search.size_y + static_cast<std::uint64_t>(p.y)) *
               search.size_x +
           static_cast<std::uint64_t>(p.x);
  };
  search.start_key = key_of(search.start);
  search.goal_key = key_of(search.goal);

  if (search.start_key == search.goal_key) {
    search.finished = true;
    search.found = true;
    search.cost = 0;
    search.points.clear();
    self.done = true;
    return;
  }

  // The start is exempt (an agent may be embedded in geometry) but the goal
  // must be enterable.
  if (!path::passable(search.view.tile(search.goal.x, search.goal.y, search.goal.z))) {
    finish_failure(search);
    self.done = true;
    return;
  }

  const ChunkPos start_chunk{static_cast<std::int16_t>(search.start.x / Chunk::SIZE),
                             static_cast<std::int16_t>(search.start.y / Chunk::SIZE),
                             static_cast<std::int16_t>(search.start.z / Chunk::SIZE)};
  const ChunkPos goal_chunk{static_cast<std::int16_t>(search.goal.x / Chunk::SIZE),
                            static_cast<std::int16_t>(search.goal.y / Chunk::SIZE),
                            static_cast<std::int16_t>(search.goal.z / Chunk::SIZE)};
  const bool crosses_chunks = start_chunk.x != goal_chunk.x || start_chunk.y != goal_chunk.y ||
                              start_chunk.z != goal_chunk.z;
  if (crosses_chunks) {
    // Hierarchical corridor (M4-PATH-02): region tier, then the chunk tier
    // restricted to those regions, then a flat chunk retry. A corridor is a
    // guide only; the unrestricted retry in step() keeps the result correct.
    bool used_regions = false;
    search.restricted = path::build_hierarchical_corridor(*search.world, search.start, search.goal,
                                                          search.chunk_allowed, search.chunk_dims,
                                                          search.hierarchical, used_regions);
    if (search.restricted && search.schedule != nullptr) {
      if (used_regions) {
        ++search.schedule->region_routes;
      } else {
        ++search.schedule->chunk_routes;
      }
    }
  }

  arm_start(search);
}

void restart_unrestricted(PathSearch::Impl& search) {
  search.nodes.clear();
  search.open.clear();
  search.restricted = false;
  search.unrestricted_retry_done = true;
  arm_start(search);
}

// Hands a finished search to the path cache (M4-PATH-02). Admitted outcomes are
// cached; cancellations and deadline aborts are not, because they say nothing
// about the geometry.
void store_cache(PathSearch::Impl& search) {
  if (search.cache == nullptr || search.cache_stored || !search.finished || search.aborted) {
    return;
  }
  search.cache_stored = true;
  const PathResult result = make_result(search, search.request.search_id);
  search.cache->insert(*search.world, search.cache_key, result);
}

PathResult step_search(PathSearch& self, std::uint32_t budget_nodes) {
  PathResult result;
  result.search_id = self.search_id;

  if (self.impl == nullptr) {
    self.done = true;
    return result;
  }

  PathSearch::Impl& search = *self.impl;
  if (!search.started) {
    if (search.prepopulated) {
      // Served from the cache in PathService::create(). Admission control still
      // applies: an expired or cancelled request never releases a cached path.
      search.started = true;
      if (is_expired(search)) {
        search.aborted = true;
        finish_failure(search);
      } else {
        search.finished = true;
        search.found = search.cached.found;
        search.cost = search.cached.cost;
        search.points = search.cached.points;
      }
      self.done = true;
      return make_result(search, self.search_id);
    }
    begin_search(self);
  }
  if (search.finished) {
    self.done = true;
    return make_result(search, self.search_id);
  }
  if (is_expired(search)) {
    search.aborted = true;
    finish_failure(search);
    self.done = true;
    return make_result(search, self.search_id);
  }

  std::uint32_t expanded = 0;
  while (expanded < budget_nodes) {
    if (search.open.empty()) {
      if (search.restricted && !search.unrestricted_retry_done) {
        restart_unrestricted(search);
        continue;
      }
      finish_failure(search);
      self.done = true;
      return make_result(search, self.search_id);
    }

    const path::HeapEntry entry = search.open.pop();
    path::NodeRecord* node = search.nodes.find(entry.key);
    if (node == nullptr || (node->state & path::kNodeClosed) != 0 || node->g != entry.g) {
      continue; // stale heap entry
    }
    node->state |= path::kNodeClosed;
    ++expanded;

    if (entry.key == search.goal_key) {
      search.found = reconstruct(search);
      search.cost = search.found ? entry.g : 0;
      search.finished = true;
      self.done = true;
      return make_result(search, self.search_id);
    }

    const std::uint32_t base_g = node->g;
    const Vec3i current = position_of(search, entry.key);
    const std::uint64_t current_key = entry.key;

    for (int dz = -1; dz <= 1; ++dz) {
      for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
          if (dx == 0 && dy == 0 && dz == 0) {
            continue;
          }
          const int nx = static_cast<int>(current.x) + dx;
          const int ny = static_cast<int>(current.y) + dy;
          const int nz = static_cast<int>(current.z) + dz;
          if (!search.view.in_bounds(nx, ny, nz)) {
            continue;
          }
          if (search.restricted) {
            const int cx = nx / Chunk::SIZE;
            const int cy = ny / Chunk::SIZE;
            const int cz = nz / Chunk::SIZE;
            const std::size_t chunk_index =
                (static_cast<std::size_t>(cz) * static_cast<std::size_t>(search.chunk_dims.y) +
                 static_cast<std::size_t>(cy)) *
                    static_cast<std::size_t>(search.chunk_dims.x) +
                static_cast<std::size_t>(cx);
            if (chunk_index >= search.chunk_allowed.size() ||
                search.chunk_allowed[chunk_index] == 0) {
              continue;
            }
          }
          const Tile& tile = search.view.tile(nx, ny, nz);
          if (!path::passable(tile)) {
            continue;
          }
          const int axes = (dx != 0 ? 1 : 0) + (dy != 0 ? 1 : 0) + (dz != 0 ? 1 : 0);
          const std::uint32_t next_g = base_g + path::entry_cost(tile, axes > 1);
          if (search.request.max_cost != 0 && next_g > search.request.max_cost) {
            continue;
          }
          const std::uint64_t next_key =
              (static_cast<std::uint64_t>(nz) * search.size_y + static_cast<std::uint64_t>(ny)) *
                  search.size_x +
              static_cast<std::uint64_t>(nx);
          const Vec3i next{static_cast<std::int16_t>(nx), static_cast<std::int16_t>(ny),
                           static_cast<std::int16_t>(nz)};
          const std::uint32_t estimate =
              octile3(next.x - search.goal.x, next.y - search.goal.y, next.z - search.goal.z);

          path::NodeRecord* existing = search.nodes.find(next_key);
          if (existing == nullptr) {
            path::NodeRecord& inserted = search.nodes.insert(next_key);
            inserted.g = next_g;
            inserted.parent = current_key;
            search.open.push(path::HeapEntry{next_g + estimate, estimate, next_g, next_key});
          } else if ((existing->state & path::kNodeClosed) == 0 && next_g < existing->g) {
            existing->g = next_g;
            existing->parent = current_key;
            search.open.push(path::HeapEntry{next_g + estimate, estimate, next_g, next_key});
          }
        }
      }
    }
  }

  result.partial = !search.finished;
  return result;
}

} // namespace

PathSearch::~PathSearch() {
  delete impl;
}

PathSearch::PathSearch(PathSearch&& other) noexcept
    : impl(other.impl), search_id(other.search_id), done(other.done) {
  other.impl = nullptr;
  other.search_id = kInvalidPathSearch;
  other.done = true;
}

PathSearch& PathSearch::operator=(PathSearch&& other) noexcept {
  if (this != &other) {
    delete impl;
    impl = other.impl;
    search_id = other.search_id;
    done = other.done;
    other.impl = nullptr;
    other.search_id = kInvalidPathSearch;
    other.done = true;
  }
  return *this;
}

PathResult PathSearch::step(std::uint32_t budget_nodes) {
  const PathResult result = step_search(*this, budget_nodes);
  if (impl != nullptr) {
    // Cache the finished outcome (M4-PATH-02); a hit on the next request
    // returns this exact path without touching the open set.
    store_cache(*impl);
  }
  return result;
}

} // namespace nd
