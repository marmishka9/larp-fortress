// tests/world/weather/weather_perf.cpp — перф-тест задачи M9-WEATHER-01.
//
// Зона: tests/world/weather/** (AGENTS.md §2). Отдельный main без Catch2,
// чтобы бюджет проверялся и при fallback-раннере. CTest: `weather_perf`.
//
// Сцена: 10k последовательных тиков (acceptance: < 5 мс Debug). Основной тик —
// O(1); отрезки погоды переключаются редко и стоят O(1) за переход. Первые
// 2000 тиков — прогрев (первый tick строит расписание), затем best-of-3 по
// 10k тиков: так измерение не зависит от разовой раскрутки.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "weather.hpp"

namespace {

using Clock = std::chrono::steady_clock;

double millis(Clock::duration duration) {
  return std::chrono::duration<double, std::milli>(duration).count();
}

} // namespace

int main() {
  constexpr std::uint64_t kTicks = 10'000;
  constexpr int kRuns = 3;
#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  constexpr double kBudgetMs = 50.0;
#else
  constexpr double kBudgetMs = 5.0; // acceptance: 10k тиков < 5 мс Debug
#endif

  nd::WeatherConfig config;
  config.seed = 20261213;
  config.transition_min_ticks = nd::kWeatherDefaultMinTicks;
  config.transition_max_ticks = nd::kWeatherDefaultMaxTicks;

  std::vector<double> samples;
  samples.reserve(kRuns);
  for (int run = 0; run < kRuns; ++run) {
    nd::WeatherSystem weather(config);
    // Прогрев: первый tick создаёт отрезок, дальше путь «горячий».
    for (nd::Tick now = 0; now < 2'000; ++now) {
      weather.tick(now);
    }

    const Clock::time_point start = Clock::now();
    for (nd::Tick now = 2'000; now < 2'000 + kTicks; ++now) {
      weather.tick(now);
    }
    samples.push_back(millis(Clock::now() - start));
  }

  const double best = *std::min_element(samples.begin(), samples.end());
  std::printf("weather_perf: %llu ticks best %.3f ms (budget %.1f ms)\n",
              static_cast<unsigned long long>(kTicks), best, kBudgetMs);
  return best < kBudgetMs ? 0 : 1;
}
