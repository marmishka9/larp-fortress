// tests/sim/memorial/test_memorial_queries_perf.cpp — перф-бюджет M30-MEM-02
// (зона tests/sim/memorial/**).
//
// Acceptance: сводка по 65535 могилам (максимальная ёмкость могильника)
// укладывается в 2 мс Debug. Замер — только summary(): подготовка могильника
// и данных вне таймера. summary() не аллоцирует, поэтому 16 прогонов подряд
// меряют тот же линейный проход без роста памяти.

#include <chrono>
#include <cstdint>
#include <vector>

#include "memorial.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::EntityId entity(std::uint32_t raw) {
  return static_cast<nd::EntityId>(raw);
}

} // namespace

TEST_CASE("sim_memorial: summary of 65535 graves under 2 ms", "[sim_memorial][perf]") {
  constexpr std::uint32_t kCount = nd::kMaxMemorialCapacity; // 65535
  constexpr int kRuns = 16;

  std::vector<nd::Grave> graves(kCount);
  for (std::uint32_t i = 0; i < kCount; ++i) {
    graves[i].deceased = entity(i + 1);
    graves[i].year = (i % 2u == 0u) ? i : (kCount - i); // нарочно не монотонно
    graves[i].cause = static_cast<nd::GraveCause>(i % 6u);
    graves[i].site = i;
  }

  nd::MemorialSystem memorial(kCount);
  for (const nd::Grave& grave : graves) {
    memorial.add_grave(grave);
  }
  REQUIRE(memorial.size() == kCount);
  REQUIRE(memorial.full());

  std::uint32_t last_oldest = 0;
  std::uint32_t last_newest = 0;
  const auto start = std::chrono::steady_clock::now();
  for (int run = 0; run < kRuns; ++run) {
    const nd::MemorialSummary summary = memorial.summary();
    last_oldest = summary.oldest_year;
    last_newest = summary.newest_year;
  }
  const auto elapsed =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

  // Годы: чётные i дают 0..65534, нечётные — 65534..2; диапазон 0..65534.
  REQUIRE(last_oldest == 0);
  REQUIRE(last_newest == kCount - 1);

  const double per_run_ms = elapsed / static_cast<double>(kRuns);
  REQUIRE(per_run_ms < 2.0);
}
