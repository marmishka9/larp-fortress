// tests/world/path/test_path.cpp — тесты задачи M4-PATH-01.
//
// Зона: tests/world/path/** (AGENTS.md §2). Покрытие:
//   * прямая линия: found, cost, старт исключён, точки смежные;
//   * обход стены: путь огибает стену и не входит в непроходимые тайлы;
//   * диагональ: 26-соседство и диагональная стоимость 14;
//   * недостижимая цель: found=false, done=true, partial=false;
//   * 512 тайлов: среднее время по 20 прогонам < 2 мс (грубый смоук);
//   * step с budget=1: partial, продолжение даёт тот же путь, что one-shot;
//   * deadline_tick и явная отмена останавливают поиск; priority не меняет
//     результат;
//   * пустой мир, координаты вне границ, start==goal, max_cost;
//   * большой (1000 тайлов по x) мир: ключи узлов не переполняются;
//   * путь через границы чанков (макро-уровень) остаётся связным.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "contracts/world.hpp"
#include "path_cost.hpp"
#include "path_service.hpp"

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
  // Non-const access forces TileGrid allocation, so the search sees real tiles
  // with the flags the tests write instead of the out-of-bounds fallback.
  world.at(v(0, 0, 0)).type = nd::path::kTileTypeFloor;
}

void block(nd::World& world, Vec3i p) {
  world.at(p).type = nd::path::kTileTypeWall;
}

nd::PathResult run(nd::PathSearch& search, std::uint32_t budget = 100000) {
  nd::PathResult result;
  for (int guard = 0; guard < 1000000 && !search.done; ++guard) {
    result = search.step(budget);
  }
  return result;
}

bool adjacent(Vec3i a, Vec3i b) {
  const int dx = a.x > b.x ? a.x - b.x : b.x - a.x;
  const int dy = a.y > b.y ? a.y - b.y : b.y - a.y;
  const int dz = a.z > b.z ? a.z - b.z : b.z - a.z;
  return dx <= 1 && dy <= 1 && dz <= 1 && (dx + dy + dz) > 0;
}

bool same_point(Vec3i a, Vec3i b) {
  return a.x == b.x && a.y == b.y && a.z == b.z;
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

} // namespace

TEST_CASE("world_path: straight line returns start-exclusive points", "[world_path]") {
  nd::World world;
  make_world(world, 16, 8, 8);

  nd::PathService service;
  nd::PathRequest request;
  request.from = v(2, 2, 2);
  request.to = v(12, 2, 2);
  request.budget_nodes = 64;

  nd::PathSearch search = service.create(world, request);
  REQUIRE(search.search_id != nd::kInvalidPathSearch);
  REQUIRE(service.last_assigned() == search.search_id);

  const nd::PathResult result = run(search);
  REQUIRE(search.done);
  REQUIRE(result.found);
  REQUIRE_FALSE(result.partial);
  REQUIRE(result.search_id == search.search_id);
  REQUIRE(result.points.size() == 10);
  REQUIRE(result.cost == 100);
  REQUIRE(path_is_valid(result, request.from, request.to));
  REQUIRE(same_point(result.points.front(), v(3, 2, 2)));
  REQUIRE(same_point(result.points.back(), request.to));
}

TEST_CASE("world_path: detours around a wall", "[world_path]") {
  nd::World world;
  make_world(world, 16, 8, 8);
  // Solid plane at x == 8, open only at z == 7.
  for (int y = 0; y < 8; ++y) {
    for (int z = 0; z < 7; ++z) {
      block(world, v(8, y, z));
    }
  }

  nd::PathService service;
  nd::PathRequest request;
  request.from = v(2, 3, 3);
  request.to = v(13, 3, 3);

  nd::PathSearch search = service.create(world, request);
  const nd::PathResult result = run(search);

  REQUIRE(result.found);
  REQUIRE(path_is_valid(result, request.from, request.to));
  REQUIRE(result.cost > 110); // straight distance is 11 steps * 10
  bool crossed_above_wall = false;
  for (const Vec3i& point : result.points) {
    REQUIRE(world.at(point).type != nd::path::kTileTypeWall);
    if (point.x == 8) {
      REQUIRE(point.z == 7);
      crossed_above_wall = true;
    }
  }
  REQUIRE(crossed_above_wall);
}

TEST_CASE("world_path: diagonal steps use the 14-cost neighbourhood", "[world_path]") {
  nd::World world;
  make_world(world, 8, 8, 8);

  nd::PathService service;
  nd::PathRequest request;
  request.from = v(0, 0, 0);
  request.to = v(5, 5, 5);

  nd::PathSearch search = service.create(world, request);
  const nd::PathResult result = run(search);

  REQUIRE(result.found);
  REQUIRE(path_is_valid(result, request.from, request.to));
  REQUIRE(result.points.size() == 5);
  REQUIRE(result.cost == 70); // five (1,1,1) steps at cost 14
  REQUIRE(same_point(result.points.front(), v(1, 1, 1)));
  REQUIRE(same_point(result.points.back(), v(5, 5, 5)));
}

TEST_CASE("world_path: unreachable goal finishes as not found", "[world_path]") {
  nd::World world;
  make_world(world, 8, 8, 8);
  const Vec3i goal = v(4, 4, 4);
  // 26-neighbourhood is used, so seal the whole 3x3x3 shell around the goal.
  for (int dz = -1; dz <= 1; ++dz) {
    for (int dy = -1; dy <= 1; ++dy) {
      for (int dx = -1; dx <= 1; ++dx) {
        if (dx != 0 || dy != 0 || dz != 0) {
          block(world, v(4 + dx, 4 + dy, 4 + dz));
        }
      }
    }
  }

  nd::PathService service;
  nd::PathRequest request;
  request.from = v(0, 0, 0);
  request.to = goal;

  nd::PathSearch search = service.create(world, request);
  const nd::PathResult result = run(search);

  REQUIRE(search.done);
  REQUIRE_FALSE(result.found);
  REQUIRE_FALSE(result.partial);
  REQUIRE(result.points.empty());
}

TEST_CASE("world_path: path spanning chunk boundaries stays connected", "[world_path]") {
  nd::World world;
  make_world(world, 48, 16, 16);

  nd::PathService service;
  nd::PathRequest request;
  request.from = v(1, 1, 1);
  request.to = v(46, 14, 14);

  nd::PathSearch search = service.create(world, request);
  const nd::PathResult result = run(search);

  REQUIRE(result.found);
  REQUIRE(path_is_valid(result, request.from, request.to));
  REQUIRE(result.points.size() > 1);
}

TEST_CASE("world_path: 512-tile search averages under 2 ms", "[world_path]") {
  nd::World world;
  make_world(world, 520, 2, 2);

  nd::PathService service;
  nd::PathRequest request;
  request.from = v(0, 0, 0);
  request.to = v(511, 0, 0);
  request.budget_nodes = 100000;

  constexpr int kRuns = 20;
  std::vector<double> samples;
  samples.reserve(kRuns);
  double create_total = 0.0;
  double step_total = 0.0;
  for (int i = 0; i < kRuns; ++i) {
    const auto start = std::chrono::steady_clock::now();
    nd::PathSearch search = service.create(world, request);
    const auto after_create = std::chrono::steady_clock::now();
    const nd::PathResult result = run(search, 100000);
    const auto finish = std::chrono::steady_clock::now();
    REQUIRE(result.found);
    const std::chrono::duration<double, std::milli> create_time = after_create - start;
    const std::chrono::duration<double, std::milli> step_time = finish - after_create;
    create_total += create_time.count();
    step_total += step_time.count();
    const std::chrono::duration<double, std::milli> elapsed = finish - start;
    samples.push_back(elapsed.count());
  }

  double total = 0.0;
  for (double sample : samples) {
    total += sample;
  }
  const double average = total / static_cast<double>(kRuns);
  std::sort(samples.begin(), samples.end());
  const double p50 = samples[kRuns / 2];
  const double p95 = samples[kRuns - 2];
  std::printf("[world_path] path_512 avg=%.3f ms p50=%.3f ms p95=%.3f ms "
              "create=%.3f ms step=%.3f ms\n",
              average, p50, p95, create_total / kRuns, step_total / kRuns);

#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  constexpr double kAverageBudgetMs = 100.0;
#elif defined(NDEBUG)
  constexpr double kAverageBudgetMs = 2.0;
#else
  // Debug-сборка без оптимизаций: бюджет release-гейта проверяется в Release,
  // в Debug допускаем запас, иначе тест флейкует на границе.
  constexpr double kAverageBudgetMs = 20.0;
#endif
  REQUIRE(average < kAverageBudgetMs);
}

TEST_CASE("world_path: tiny budget resumes the same path", "[world_path]") {
  nd::World world;
  make_world(world, 32, 1, 1);

  nd::PathService service;
  nd::PathRequest request;
  request.from = v(0, 0, 0);
  request.to = v(30, 0, 0);

  nd::PathSearch search = service.create(world, request);
  const nd::PathResult first = search.step(1);
  REQUIRE(first.partial);
  REQUIRE_FALSE(search.done);

  const nd::PathResult resumed = run(search, 3);
  REQUIRE(search.done);
  REQUIRE(resumed.found);
  REQUIRE_FALSE(resumed.partial);

  nd::PathSearch one_shot = service.create(world, request);
  const nd::PathResult expected = run(one_shot, 1000);
  REQUIRE(expected.found);
  REQUIRE(resumed.cost == expected.cost);
  REQUIRE(same_points(resumed.points, expected.points));
}

TEST_CASE("world_path: deadline and explicit cancel stop stale searches", "[world_path]") {
  nd::World world;
  make_world(world, 32, 1, 1);

  nd::PathService service;

  nd::PathRequest request;
  request.from = v(0, 0, 0);
  request.to = v(30, 0, 0);

  // now == deadline is still alive ("cancel after this tick").
  request.deadline_tick = 5;
  service.begin_tick(5);
  nd::PathSearch alive = service.create(world, request);
  REQUIRE(run(alive).found);

  // now > deadline: the next slice is a final not-found result.
  service.begin_tick(6);
  nd::PathSearch expired = service.create(world, request);
  const nd::PathResult expired_result = expired.step(8);
  REQUIRE(expired.done);
  REQUIRE_FALSE(expired_result.found);
  REQUIRE_FALSE(expired_result.partial);

  // Explicit cancel behaves the same way.
  request.deadline_tick = 0;
  nd::PathSearch cancelled = service.create(world, request);
  service.cancel(cancelled.search_id);
  REQUIRE(service.cancelled(cancelled.search_id));
  const nd::PathResult cancelled_result = cancelled.step(8);
  REQUIRE(cancelled.done);
  REQUIRE_FALSE(cancelled_result.found);
  REQUIRE_FALSE(cancelled_result.partial);
}

TEST_CASE("world_path: priority is scheduler metadata, not a result change", "[world_path]") {
  nd::World world;
  make_world(world, 24, 4, 4);

  nd::PathService service;
  nd::PathRequest low;
  low.from = v(0, 0, 0);
  low.to = v(20, 2, 2);
  low.priority = 255;

  nd::PathRequest high = low;
  high.priority = 0;

  nd::PathSearch first = service.create(world, low);
  nd::PathSearch second = service.create(world, high);
  REQUIRE(service.priority(first.search_id) == 255);
  REQUIRE(service.priority(second.search_id) == 0);
  REQUIRE(service.active_searches() == 2);

  nd::PathResult a;
  nd::PathResult b;
  for (int guard = 0; guard < 10000 && (!first.done || !second.done); ++guard) {
    if (!first.done) {
      a = first.step(7);
    }
    if (!second.done) {
      b = second.step(7);
    }
  }
  if (first.done) {
    a = first.step(1);
  }
  if (second.done) {
    b = second.step(1);
  }

  REQUIRE(a.found);
  REQUIRE(b.found);
  REQUIRE(a.cost == b.cost);
  REQUIRE(same_points(a.points, b.points));
}

TEST_CASE("world_path: empty world and degenerate requests fail cleanly", "[world_path]") {
  nd::PathService service;

  nd::World empty;
  nd::PathRequest request;
  request.from = v(0, 0, 0);
  request.to = v(1, 0, 0);
  nd::PathSearch on_empty = service.create(empty, request);
  const nd::PathResult empty_result = run(on_empty);
  REQUIRE(on_empty.done);
  REQUIRE_FALSE(empty_result.found);

  // A default-constructed search has no impl and must not crash.
  nd::PathSearch standalone;
  const nd::PathResult standalone_result = standalone.step(16);
  REQUIRE(standalone.done);
  REQUIRE_FALSE(standalone_result.found);

  nd::World world;
  make_world(world, 16, 4, 4);

  nd::PathRequest outside;
  outside.from = v(-1, 0, 0);
  outside.to = v(10, 0, 0);
  nd::PathSearch bad_from = service.create(world, outside);
  REQUIRE_FALSE(run(bad_from).found);

  outside.from = v(0, 0, 0);
  outside.to = v(16, 0, 0);
  nd::PathSearch bad_to = service.create(world, outside);
  REQUIRE_FALSE(run(bad_to).found);

  nd::PathRequest same;
  same.from = v(3, 1, 1);
  same.to = v(3, 1, 1);
  nd::PathSearch zero_length = service.create(world, same);
  const nd::PathResult zero = run(zero_length);
  REQUIRE(zero.found);
  REQUIRE_FALSE(zero.partial);
  REQUIRE(zero.cost == 0);
  REQUIRE(zero.points.empty());
}

TEST_CASE("world_path: max_cost bounds the search and large extents keep keys safe",
          "[world_path]") {
  nd::World world;
  make_world(world, 16, 4, 4);

  nd::PathService service;
  nd::PathRequest request;
  request.from = v(0, 0, 0);
  request.to = v(10, 0, 0);

  request.max_cost = 50; // true cost is 100
  nd::PathSearch too_cheap = service.create(world, request);
  REQUIRE_FALSE(run(too_cheap).found);

  request.max_cost = 100;
  nd::PathSearch affordable = service.create(world, request);
  REQUIRE(run(affordable).found);

  // 1000 tiles along x exercises 64-bit node keys and chunk routing.
  nd::World wide;
  make_world(wide, 1000, 3, 3);
  nd::PathRequest long_request;
  long_request.from = v(0, 0, 0);
  long_request.to = v(999, 2, 2);
  nd::PathSearch long_search = service.create(wide, long_request);
  const nd::PathResult long_result = run(long_search);
  REQUIRE(long_result.found);
  REQUIRE(path_is_valid(long_result, long_request.from, long_request.to));
}
