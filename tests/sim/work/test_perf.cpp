// tests/sim/work/test_perf.cpp — грубый бюджет M4-WORK-01.
//
// Сценарий: 100 жителей × 100 тиков на WorkSystem. Работы — 100 копаний по
// одному work-юниту; жители стоят на своих целях. Тест ловит патологический
// горячий путь (линейный поиск в раздаче/завершении), а не точную стоимость
// реального AI. p95, а не среднее: разовые промахи кеша не должны маскировать
// хвост.
//
// Бюджет docs/PERFORMANCE.md §2 для «AI и выбор работ» — 4 мс на 0,5 Гц.
// Здесь строже по частоте (каждый вызов tick) и мягче по времени:
//   * Debug   — 10 мс/тик (неоптимизированные векторы и проверки);
//   * Release — 3 мс/тик.
// «Без утечек» проверяется по инвариантам: после всех тиков нет живых работ,
// завершены ровно 100, система разрушается через RAII без ручного free.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "work_system.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

using nd::EntityId;
using nd::Vec3i;

Vec3i tile(int x, int y = 0, int z = 0) {
  return Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
               static_cast<std::int16_t>(z)};
}

EntityId worker(std::uint32_t id) {
  return static_cast<EntityId>(id);
}

} // namespace

TEST_CASE("sim_work: 100 residents x 100 ticks within budget and without leaks",
          "[sim_work][perf]") {
  constexpr std::size_t kResidents = 100;
  constexpr std::size_t kTicks = 100;
#if defined(NDEBUG)
  constexpr double kBudgetMsPerTick = 3.0;
#else
  constexpr double kBudgetMsPerTick = 10.0;
#endif

  nd::World world;
  world.size = tile(16, 16, 4);
  world.at(tile(0, 0, 0)).type = nd::work::kTileTypeEmpty;

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);

  std::vector<Vec3i> targets;
  targets.reserve(kResidents);
  for (std::size_t i = 0; i < kResidents; ++i) {
    const int x = static_cast<int>(i % 10);
    const int y = static_cast<int>(i / 10);
    const Vec3i target = tile(x, y, 0);
    world.at(target).type = nd::work::kTileTypeFloor;
    targets.push_back(target);
    REQUIRE(system.add_worker(worker(static_cast<std::uint32_t>(i + 1)), target));
  }
  for (const Vec3i& target : targets) {
    REQUIRE(system.add_dig(target, 3, 1) != 0);
  }

  std::vector<double> samples(kTicks);
  for (std::size_t tick = 0; tick < kTicks; ++tick) {
    const auto start = std::chrono::steady_clock::now();
    system.tick();
    const auto end = std::chrono::steady_clock::now();
    samples[tick] = std::chrono::duration<double, std::milli>(end - start).count();
  }

  REQUIRE(system.completed_count() == kResidents);
  REQUIRE(system.job_count() == 0);
  REQUIRE(system.worker_count() == kResidents);

  std::sort(samples.begin(), samples.end());
  const std::size_t p95_index = (kTicks * 95u) / 100u;
  const double p95 = samples[p95_index];
  std::printf("sim_work perf: p95=%.3f ms/tick, median=%.3f ms/tick (%zu residents)\n", p95,
              samples[kTicks / 2], kResidents);
  REQUIRE(p95 < kBudgetMsPerTick);
}
