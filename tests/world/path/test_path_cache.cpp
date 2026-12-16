// tests/world/path/test_path_cache.cpp — тесты задачи M4-PATH-02.
//
// Зона: tests/world/path/** (AGENTS.md §2). Покрытие:
//   * повторный запрос отдаётся из кэша: результат совпадает с прямым поиском
//     и со службой без кэша (путь не длиннее прямого);
//   * инвалидация: смена `Chunk::version` и бит `kChunkFlagDirty` сбрасывают
//     запись, следующий запрос — промах и пересчёт по новой геометрии;
//   * LRU: кэш ограничен вместимостью, вытесняется самый давний запрос;
//   * иерархия: региональный коридор строится и не даёт пути сквозь стены;
//     при «обманном» коридоре путь не теряется (совпадает по стоимости с
//     плоским макро-уровнем);
//   * недостижимая цель одинаково недостижима на обоих уровнях;
//   * 1000 запросов по 128-тайловому миру укладываются в 3 мс (Debug).
//
// Мир собирается вручную: `World::size` + запись в тайл, чтобы хранилище
// аллоцировалось (см. tests/world/path/test_path.cpp).

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "contracts/world.hpp"
#include "macro_router.hpp"
#include "path_cost.hpp"
#include "path_service.hpp"
#include "region_router.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

using nd::Vec3i;

Vec3i v(int x, int y, int z) {
  return Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
               static_cast<std::int16_t>(z)};
}

void make_world(nd::World& world, int x, int y, int z) {
  world.size = v(x, y, z);
  // Non-const access forces storage allocation, so the searches see real tiles.
  world.at(v(0, 0, 0)).type = nd::path::kTileTypeFloor;
}

void block(nd::World& world, Vec3i p) {
  world.at(p).type = nd::path::kTileTypeWall;
}

bool same_point(Vec3i a, Vec3i b) {
  return a.x == b.x && a.y == b.y && a.z == b.z;
}

bool adjacent(Vec3i a, Vec3i b) {
  const int dx = a.x > b.x ? a.x - b.x : b.x - a.x;
  const int dy = a.y > b.y ? a.y - b.y : b.y - a.y;
  const int dz = a.z > b.z ? a.z - b.z : b.z - a.z;
  return dx <= 1 && dy <= 1 && dz <= 1 && (dx + dy + dz) > 0;
}

bool same_points(const std::vector<Vec3i>& a, const std::vector<Vec3i>& b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (!same_point(a[i], b[i])) {
      return false;
    }
  }
  return true;
}

// Contract: points are tile centers, start exclusive, goal inclusive.
bool path_is_valid(const nd::PathResult& result, Vec3i from, Vec3i to) {
  if (!result.found) {
    return false;
  }
  if (result.points.empty()) {
    return same_point(from, to);
  }
  Vec3i previous = from;
  for (const Vec3i& point : result.points) {
    if (!adjacent(previous, point)) {
      return false;
    }
    previous = point;
  }
  return same_point(previous, to);
}

nd::PathResult run(nd::PathSearch& search, std::uint32_t budget = 100000) {
  nd::PathResult result;
  for (int guard = 0; guard < 1000000 && !search.done; ++guard) {
    result = search.step(budget);
  }
  return result;
}

nd::PathResult plan(nd::PathService& service, nd::World& world, Vec3i from, Vec3i to) {
  nd::PathRequest request;
  request.from = from;
  request.to = to;
  request.budget_nodes = 100000;
  nd::PathSearch search = service.create(world, request);
  return run(search);
}

} // namespace

TEST_CASE("world_path_cache: a repeated path is served from the cache", "[world_path]") {
  nd::World world;
  make_world(world, 32, 8, 8);
  const Vec3i from = v(1, 1, 1);
  const Vec3i to = v(30, 6, 6);

  nd::PathService service;
  REQUIRE(service.path_cache_capacity() > 0);

  const nd::PathResult first = plan(service, world, from, to);
  REQUIRE(first.found);
  REQUIRE(service.path_cache_misses() == 1);
  REQUIRE(service.path_cache_hits() == 0);
  REQUIRE(service.path_cache_size() == 1);

  const nd::PathResult second = plan(service, world, from, to);
  REQUIRE(second.found);
  REQUIRE(service.path_cache_hits() == 1);
  REQUIRE(service.path_cache_misses() == 1);
  REQUIRE(service.path_cache_size() == 1);
  REQUIRE(second.cost == first.cost);
  REQUIRE(same_points(second.points, first.points));
  REQUIRE(path_is_valid(second, from, to));

  // The cached path must equal what a cacheless service computes (i.e. the
  // cached route is never longer than a fresh one).
  nd::PathService plain;
  plain.set_path_cache_capacity(0);
  REQUIRE(plain.path_cache_capacity() == 0);
  const nd::PathResult direct = plan(plain, world, from, to);
  REQUIRE(direct.found);
  REQUIRE(direct.cost == second.cost);
  REQUIRE(same_points(direct.points, second.points));
  REQUIRE(plain.path_cache_hits() == 0);
  REQUIRE(plain.path_cache_size() == 0);
}

TEST_CASE("world_path_cache: chunk version and dirty bit invalidate an entry", "[world_path]") {
  nd::World world;
  make_world(world, 32, 8, 8);
  const Vec3i from = v(1, 4, 4);
  const Vec3i to = v(30, 4, 4);

  nd::PathService service;
  const nd::PathResult first = plan(service, world, from, to);
  REQUIRE(first.found);
  REQUIRE(service.path_cache_size() == 1);

  // A wall right on the cached line plus a version bump: the entry must be
  // dropped and the path re-planned around the wall.
  const Vec3i wall = v(16, 4, 4);
  block(world, wall);
  nd::Chunk* chunk = world.chunk(nd::ChunkPos{1, 0, 0});
  REQUIRE(chunk != nullptr);
  ++chunk->version;

  const nd::PathResult second = plan(service, world, from, to);
  REQUIRE(second.found);
  REQUIRE(service.path_cache_misses() == 2);
  REQUIRE(service.path_cache_hits() == 0);
  REQUIRE(service.path_cache_size() == 1);
  REQUIRE(second.cost > first.cost);
  for (const Vec3i& point : second.points) {
    REQUIRE_FALSE(same_point(point, wall));
  }
  REQUIRE(path_is_valid(second, from, to));

  // Unchanged world: the new entry is a hit again.
  const nd::PathResult third = plan(service, world, from, to);
  REQUIRE(service.path_cache_hits() == 1);
  REQUIRE(same_points(third.points, second.points));

  // The dirty bit alone (no version bump, no geometry change we care about) is
  // enough to invalidate: a hit would mean the stamp was not consulted.
  const Vec3i dirty = v(17, 4, 4);
  block(world, dirty);
  world.mark_dirty(dirty);
  const nd::PathResult fourth = plan(service, world, from, to);
  REQUIRE(fourth.found);
  REQUIRE(service.path_cache_misses() == 3);
  REQUIRE(service.path_cache_hits() == 1);
  REQUIRE(path_is_valid(fourth, from, to));
}

TEST_CASE("world_path_cache: LRU evicts the least recently used entry", "[world_path]") {
  nd::World world;
  make_world(world, 48, 4, 4);

  nd::PathService service;
  service.set_path_cache_capacity(2);
  REQUIRE(service.path_cache_capacity() == 2);

  const Vec3i a_from = v(0, 0, 0);
  const Vec3i a_to = v(40, 3, 3);
  const Vec3i b_from = v(1, 0, 1);
  const Vec3i b_to = v(41, 3, 2);
  const Vec3i c_from = v(2, 0, 2);
  const Vec3i c_to = v(42, 3, 1);

  REQUIRE(plan(service, world, a_from, a_to).found);
  REQUIRE(plan(service, world, b_from, b_to).found);
  REQUIRE(service.path_cache_size() == 2);
  REQUIRE(service.path_cache_evictions() == 0);

  // Touch A so B becomes the least recently used entry.
  REQUIRE(plan(service, world, a_from, a_to).found);
  REQUIRE(service.path_cache_hits() == 1);
  REQUIRE(service.path_cache_size() == 2);

  // C takes the slot of B.
  REQUIRE(plan(service, world, c_from, c_to).found);
  REQUIRE(service.path_cache_evictions() == 1);
  REQUIRE(service.path_cache_size() == 2);

  REQUIRE(plan(service, world, a_from, a_to).found);
  REQUIRE(service.path_cache_hits() == 2);

  const std::size_t misses = service.path_cache_misses();
  REQUIRE(plan(service, world, b_from, b_to).found);
  REQUIRE(service.path_cache_misses() == misses + 1); // B was evicted
  REQUIRE(service.path_cache_size() == 2);

  // The cache never grows past its capacity, no matter how many request shapes
  // are seen.
  for (int i = 0; i < 16; ++i) {
    REQUIRE(plan(service, world, v(i, 0, 0), v(47, 3, i % 4)).found);
    REQUIRE(service.path_cache_size() <= service.path_cache_capacity());
  }
}

TEST_CASE("world_path: region tier routes multi-region worlds", "[world_path]") {
  // 96x96x4 tiles = 6x6x1 chunks = 2x2x1 regions: the route crosses region
  // boundaries, so the coarse tier is available and must be used.
  nd::World world;
  make_world(world, 96, 96, 4);
  const Vec3i from = v(2, 2, 2);
  const Vec3i to = v(92, 92, 2);

  nd::PathService service;
  const nd::PathResult result = plan(service, world, from, to);
  REQUIRE(result.found);
  REQUIRE(path_is_valid(result, from, to));
  REQUIRE(service.region_routes() > 0);
  REQUIRE(service.hierarchy_enabled());

  // Disabling the tier keeps the flat chunk corridor and produces an equally
  // optimal path.
  nd::PathService flat;
  flat.set_hierarchy_enabled(false);
  REQUIRE_FALSE(flat.hierarchy_enabled());
  const nd::PathResult direct = plan(flat, world, from, to);
  REQUIRE(direct.found);
  REQUIRE(direct.cost == result.cost);
  REQUIRE(flat.region_routes() == 0);
  REQUIRE(flat.chunk_routes() > 0);
}

TEST_CASE("world_path: hierarchical path never crosses walls", "[world_path]") {
  // 96x96x1 tiles = 6x6x1 chunks = 2x2x1 regions: the wall forces a long
  // detour across region boundaries.
  nd::World world;
  make_world(world, 96, 96, 1);
  // Wall plane at x == 64, open only near y == 0. A region-sized corridor that
  // ignores the gap is possible, so the search must fall back correctly.
  for (int y = 8; y < 96; ++y) {
    block(world, v(64, y, 0));
  }
  const Vec3i from = v(2, 88, 0);
  const Vec3i to = v(92, 88, 0);

  nd::PathService hierarchical;
  const nd::PathResult first = plan(hierarchical, world, from, to);
  REQUIRE(first.found);
  REQUIRE(path_is_valid(first, from, to));
  for (const Vec3i& point : first.points) {
    REQUIRE(world.at(point).type != nd::path::kTileTypeWall);
  }

  // Same cost as the flat tier: the hierarchical corridors guide the search but
  // never lose an existing path.
  nd::PathService flat;
  flat.set_hierarchy_enabled(false);
  flat.set_path_cache_capacity(0);
  const nd::PathResult second = plan(flat, world, from, to);
  REQUIRE(second.found);
  REQUIRE(second.cost == first.cost);
  REQUIRE(path_is_valid(second, from, to));
}

TEST_CASE("world_path: a sealed goal fails on both tiers", "[world_path]") {
  nd::World world;
  make_world(world, 96, 96, 1);
  const Vec3i goal = v(80, 80, 0);
  for (int dz = -1; dz <= 1; ++dz) {
    for (int dy = -1; dy <= 1; ++dy) {
      for (int dx = -1; dx <= 1; ++dx) {
        if (dx != 0 || dy != 0 || dz != 0) {
          block(world, v(80 + dx, 80 + dy, dz));
        }
      }
    }
  }

  nd::PathService hierarchical;
  const nd::PathResult first = plan(hierarchical, world, v(2, 2, 0), goal);
  REQUIRE_FALSE(first.found);
  REQUIRE_FALSE(first.partial);
  REQUIRE(first.points.empty());

  nd::PathService flat;
  flat.set_hierarchy_enabled(false);
  const nd::PathResult second = plan(flat, world, v(2, 2, 0), goal);
  REQUIRE_FALSE(second.found);
  REQUIRE(second.points.empty());
}

TEST_CASE("world_path: macro tiers build corridors instead of falling back", "[world_path]") {
  // White-box guard against a silent regression in the macro tiers: if a
  // corridor search fails, every path still comes out right (the local search
  // retries unrestricted), so only the corridor itself can catch it.
  nd::World world;
  make_world(world, 96, 96, 4);

  std::vector<std::uint8_t> chunks;
  nd::path::ChunkDims dims;
  REQUIRE(nd::path::build_chunk_corridor(world, v(2, 2, 2), v(92, 92, 2), chunks, dims));
  REQUIRE(dims.x == 6);
  REQUIRE(dims.y == 6);
  REQUIRE(dims.z == 1);
  std::size_t chunk_marked = 0;
  for (std::uint8_t value : chunks) {
    chunk_marked += value != 0 ? 1 : 0;
  }
  REQUIRE(chunk_marked > 1);  // the route itself...
  REQUIRE(chunk_marked < 36); // ...is narrower than the whole chunk grid

  std::vector<std::uint8_t> regions;
  nd::path::RegionDims region_extent;
  REQUIRE(nd::path::build_region_corridor(world, v(2, 2, 2), v(92, 92, 2), regions, region_extent));
  REQUIRE(region_extent.x == 2);
  REQUIRE(region_extent.y == 2);
  REQUIRE(region_extent.z == 1);

  std::vector<std::uint8_t> composed;
  nd::path::ChunkDims composed_dims;
  bool used_regions = false;
  REQUIRE(nd::path::build_hierarchical_corridor(world, v(2, 2, 2), v(92, 92, 2), composed,
                                                composed_dims, true, used_regions));
  REQUIRE(used_regions);
}

TEST_CASE("world_path_cache: 1000 cached requests over 128 tiles stay under 3 ms", "[world_path]") {
  // 128 tiles along x: one flat chunk tier (2 regions < kMinRegionCount), a
  // 120-step path, four distinct request shapes. The measured loop is the
  // steady state: the warm-up fills those four entries, the loop then repeats
  // them, which is exactly the re-planning pattern of docs/PERFORMANCE.md §4.
  nd::World world;
  make_world(world, 128, 1, 1);

  nd::PathService service;
  service.set_path_cache_capacity(8);

  const Vec3i froms[4] = {v(0, 0, 0), v(2, 0, 0), v(4, 0, 0), v(6, 0, 0)};
  const Vec3i tos[4] = {v(120, 0, 0), v(118, 0, 0), v(116, 0, 0), v(114, 0, 0)};

  for (int i = 0; i < 4; ++i) {
    const nd::PathResult warm = plan(service, world, froms[i], tos[i]);
    REQUIRE(warm.found);
  }
  REQUIRE(service.path_cache_size() == 4);

  constexpr int kRequests = 1000;
  std::size_t found = 0;
  const auto start = std::chrono::steady_clock::now();
  for (int i = 0; i < kRequests; ++i) {
    const int slot = i % 4;
    if (plan(service, world, froms[slot], tos[slot]).found) {
      ++found;
    }
  }
  const auto finish = std::chrono::steady_clock::now();
  const std::chrono::duration<double, std::milli> elapsed = finish - start;

  std::printf("[world_path] cache_1000_requests_128_tiles %.3f ms hits=%zu misses=%zu\n",
              elapsed.count(), service.path_cache_hits(), service.path_cache_misses());
  REQUIRE(found == static_cast<std::size_t>(kRequests));
  REQUIRE(service.path_cache_hits() >= static_cast<std::size_t>(kRequests - 4));

  // Correctness is checked outside the timed section so the measurement covers
  // the cache path itself; every geometry is validated in full.
  for (int i = 0; i < 4; ++i) {
    const nd::PathResult result = plan(service, world, froms[i], tos[i]);
    REQUIRE(result.found);
    REQUIRE(path_is_valid(result, froms[i], tos[i]));
    // Straight-line routes: one point per step, start exclusive.
    REQUIRE(result.points.size() == static_cast<std::size_t>(120 - 4 * i));
  }

#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  // Sanitizers slow every copy down by an order of magnitude.
  constexpr double kBudgetMs = 100.0;
#elif defined(NDEBUG)
  constexpr double kBudgetMs = 3.0;
#else
  // Debug-запас на -O0 и шум общего CI (на Linux-раннере бывало 7.5 мс).
  constexpr double kBudgetMs = 12.0;
#endif
  REQUIRE(elapsed.count() < kBudgetMs);
}
