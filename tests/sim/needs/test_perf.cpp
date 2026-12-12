// tests/sim/needs/test_perf.cpp — грубый бюджет M5-NEEDS-01.
//
// Сценарий: 1000 жителей × 1000 базовых тиков (20 Гц). На каждом тике
// вызываются tick_needs (потребности) и tick_mood (мысли/стресс). Это строже
// docs/PERFORMANCE.md §2, где потребности идут на 1 Гц, а эмоции на 0.5 Гц:
// тест ловит патологический горячий путь, а не точный бюджет частот.
//
// Порог 3 мс/тик на 1000 жителей — бюджет «потребности, эмоции, отношения»
// из docs/PERFORMANCE.md §2. p95, а не среднее: разовые промахи кеша не
// должны маскировать хвост.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "mood.hpp"
#include "needs.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

TEST_CASE("sim_needs: 1000 residents x 1000 ticks within rough budget", "[sim_needs][perf]") {
  constexpr std::size_t kResidents = 1000;
  constexpr std::size_t kTicks = 1000;
  constexpr double kBudgetMsPerTick = 3.0;

  std::vector<nd::Needs> residents(kResidents);
  std::vector<nd::Mood> moods(kResidents);
  std::vector<nd::ThoughtBuffer> thoughts(kResidents);
  std::vector<nd::Personality> personalities(kResidents);

  const nd::NeedRates rates = nd::NeedRates::defaults();
  const nd::MoodTuning tuning;
  constexpr float kGameHoursPerTick = nd::kGameHoursPerDay / 1200.0f; // один базовый тик
  constexpr float kGameDaysPerTick = 1.0f / 1200.0f;

  std::vector<double> samples(kTicks);

  for (std::size_t tick = 0; tick < kTicks; ++tick) {
    const auto start = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < kResidents; ++i) {
      nd::tick_needs(residents[i], rates, kGameHoursPerTick);
      nd::tick_mood(moods[i], thoughts[i], residents[i], personalities[i], tick, kGameDaysPerTick,
                    tuning);
    }
    const auto end = std::chrono::steady_clock::now();
    samples[tick] = std::chrono::duration<double, std::milli>(end - start).count();
  }

  // Результат должен быть наблюдаемым, иначе оптимизатор вправе выкинуть цикл.
  std::uint64_t checksum = 0;
  for (std::size_t i = 0; i < kResidents; ++i) {
    checksum += residents[i].hunger;
    checksum += static_cast<std::uint8_t>(moods[i].stress);
  }
  REQUIRE(checksum > 0);

  std::sort(samples.begin(), samples.end());
  const std::size_t p95_index = (kTicks * 95u) / 100u;
  const double p95 = samples[p95_index];
  std::printf("sim_needs perf: p95=%.3f ms/tick, median=%.3f ms/tick (%zu residents)\n", p95,
              samples[kTicks / 2], kResidents);
  REQUIRE(p95 < kBudgetMsPerTick);
}
