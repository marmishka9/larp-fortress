// tests/worldgen/history/test_history_perf.cpp — перф-тест history_perf.
//
// Зона: tests/worldgen/history/** (AGENTS.md §2). Бюджет: 1024x1024 карта и
// 30 лет истории должны сгенерироваться быстрее 10 с в Debug. Порог намеренно
// ослаблен (не микросекунды): цель — поймать алгоритмическую деградацию, а не
// шум машины.

#include <chrono>
#include <cstddef>
#include <cstdint>

#include "history.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::WorldMap make_map(std::int32_t size) {
  nd::WorldMap map;
  map.width = size;
  map.height = size;
  map.cells.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size));
  for (std::int32_t y = 0; y < size; ++y) {
    for (std::int32_t x = 0; x < size; ++x) {
      const std::uint32_t hash =
          static_cast<std::uint32_t>(x) * 73856093u ^ static_cast<std::uint32_t>(y) * 19349663u;
      const std::uint32_t value = hash % 1000u;
      nd::WorldCell& cell = map.cells[static_cast<std::size_t>(y) * static_cast<std::size_t>(size) +
                                      static_cast<std::size_t>(x)];
      if (value < 40u) {
        cell.elevation_m = 0;
        cell.biome = 0;
      } else {
        cell.elevation_m = static_cast<std::uint16_t>(30u + value % 1200u);
        cell.biome = static_cast<std::uint8_t>(1u + value % 12u);
      }
      cell.moisture = static_cast<std::uint16_t>(100u + value % 900u);
      cell.temperature_dk = static_cast<std::uint16_t>(2500u + value % 800u);
    }
  }
  return map;
}

} // namespace

TEST_CASE("worldgen_history: history_perf 1024x1024 over 30 years under 10 s",
          "[worldgen_history][history_perf]") {
  nd::WorldMap map = make_map(1024);
  const nd::HistoryConfig config{0x1024A11CEull, 30u, 7u, 0u};

  const auto start = std::chrono::steady_clock::now();
  const nd::HistoryResult history = nd::HistoryGenerator(config).generate(map);
  const auto stop = std::chrono::steady_clock::now();
  const double elapsed_ms = std::chrono::duration<double, std::milli>(stop - start).count();

  REQUIRE(map.width == 1024);
  REQUIRE(map.height == 1024);
  REQUIRE(!history.events.empty());
  REQUIRE(history.stats.total_events == history.events.size());
  for (const nd::HistoryEvent& event : history.events) {
    REQUIRE(event.year < config.years);
    REQUIRE(event.site < map.cells.size());
  }
  REQUIRE(elapsed_ms < 10000.0);
}
