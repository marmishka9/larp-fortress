// tests/sim/mood/test_perf.cpp — грубые бюджеты зоны tests/sim/mood/**
// (M5-MOOD-02, M30-MOOD-02).
//
// Сценарий срывов: 1000 жителей, один проход «может начаться срыв + тик срыва»
// на каждого. Длительности в сценарии заведомо длинные, поэтому все жители
// остаются в активном срыве и горячий путь восстановления (чтение мыслей и
// множители) выполняется на каждом проходе, а не вырождается в early-out.
//
// Сценарий мыслей: 1000 буферов × 1000 шагов затухания с доминантой и сводкой;
// порог 5 мс на шаг в Debug — требование задачи, строже бюджета эмоций
// docs/PERFORMANCE.md §2. p95, а не среднее: разовые промахи планировщика не
// должны маскировать хвост.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "breaks.hpp"
#include "mood.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::Thought make_thought(std::int16_t weight) {
  nd::Thought thought;
  thought.id = 1;
  thought.weight = weight;
  thought.expires_tick = 0;
  thought.about = nd::kNoEntity;
  return thought;
}

} // namespace

TEST_CASE("sim_mood_breaks: 1000 residents x 1000 passes within 1 ms", "[sim_mood][perf]") {
  constexpr std::size_t kResidents = 1000;
  constexpr std::size_t kPasses = 1000;
  constexpr double kBudgetMsPerPass = 1.0;
  constexpr float kGameDaysPerPass = 1.0f / 1200.0f; // один базовый тик

  nd::BreakTuning tuning;
  tuning.rage_days = 8.0f;
  tuning.panic_days = 8.0f;
  tuning.stupor_days = 8.0f;
  tuning.flee_days = 8.0f;

  std::vector<nd::Mood> moods(kResidents);
  std::vector<nd::Needs> needs(kResidents);
  std::vector<nd::BreakState> states(kResidents);
  std::vector<nd::ThoughtBuffer> thoughts(kResidents);

  for (std::size_t i = 0; i < kResidents; ++i) {
    moods[i].stress = static_cast<std::int16_t>(80 + (i % 21));
    for (int t = 0; t < 4; ++t) {
      thoughts[i].push(make_thought(5));
    }
    nd::maybe_start_break(states[i], moods[i], needs[i], 0.0f, static_cast<nd::Tick>(i), tuning);
  }

  std::vector<double> samples(kPasses);

  for (std::size_t pass = 0; pass < kPasses; ++pass) {
    const nd::Tick now = static_cast<nd::Tick>(pass);
    const auto start = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < kResidents; ++i) {
      if (!states[i].active()) {
        nd::maybe_start_break(states[i], moods[i], needs[i], 0.0f, now, tuning);
      }
      nd::tick_break(states[i], moods[i], thoughts[i], (i % 4) == 0, now, kGameDaysPerPass, tuning);
    }
    const auto end = std::chrono::steady_clock::now();
    samples[pass] = std::chrono::duration<double, std::milli>(end - start).count();
  }

  // Наблюдаемый результат: иначе оптимизатор вправе выкинуть цикл.
  std::uint64_t checksum = 0;
  for (std::size_t i = 0; i < kResidents; ++i) {
    checksum += static_cast<std::uint64_t>(states[i].remaining_days * 1000.0f);
    checksum += static_cast<std::uint64_t>(moods[i].stress);
  }
  REQUIRE(checksum > 0);

  std::sort(samples.begin(), samples.end());
  const std::size_t p95_index = (kPasses * 95u) / 100u;
  const double p95 = samples[p95_index];
  std::printf("sim_mood_breaks perf: p95=%.3f ms/pass, median=%.3f ms/pass (%zu residents)\n", p95,
              samples[kPasses / 2], kResidents);
  REQUIRE(p95 < kBudgetMsPerPass);
}

// Затухание/доминанта/сводка (M30-MOOD-02): 1000 буферов по 32 мысли, шаг —
// decay + dominant + summarize на каждый буфер. Порог 5 мс на шаг в Debug.
// Буферы пополняются, когда мысль истлела, поэтому горячий путь не вырождается
// в обход пустых буферов.
TEST_CASE("sim_mood_thoughts: 1000 buffers x 1000 decay steps within 5 ms", "[sim_mood][perf]") {
  constexpr std::size_t kBuffers = 1000;
  constexpr std::size_t kSteps = 1000;
  constexpr double kBudgetMsPerStep = 5.0;
  constexpr std::int16_t kWeight = 7;
  constexpr std::uint32_t kFill = nd::kMaxThoughtsPerResident;

  std::vector<nd::ThoughtBuffer> buffers(kBuffers);
  for (std::size_t b = 0; b < kBuffers; ++b) {
    for (std::uint32_t t = 0; t < kFill; ++t) {
      const bool negative = ((t + b) % 2) != 0;
      buffers[b].push(make_thought(static_cast<std::int16_t>(negative ? -kWeight : kWeight)));
    }
  }

  std::vector<double> samples(kSteps);
  std::uint64_t checksum = 0;

  for (std::size_t step = 0; step < kSteps; ++step) {
    const auto start = std::chrono::steady_clock::now();
    for (std::size_t b = 0; b < kBuffers; ++b) {
      nd::ThoughtBuffer& buffer = buffers[b];
      nd::decay_thoughts(buffer, 1);
      if (buffer.empty()) {
        for (std::uint32_t t = 0; t < kFill; ++t) {
          const bool negative = ((t + b + step) % 2) != 0;
          buffer.push(make_thought(static_cast<std::int16_t>(negative ? -kWeight : kWeight)));
        }
      }
      const nd::Thought* dominant = nd::dominant_thought(buffer);
      const nd::ThoughtSummary summary = nd::summarize(buffer);
      checksum += summary.positive + summary.negative + summary.neutral;
      const int weight = dominant != nullptr ? static_cast<int>(dominant->weight) : 0;
      checksum += static_cast<std::uint64_t>(weight < 0 ? -weight : weight);
    }
    const auto end = std::chrono::steady_clock::now();
    samples[step] = std::chrono::duration<double, std::milli>(end - start).count();
  }

  REQUIRE(checksum > 0);

  std::sort(samples.begin(), samples.end());
  const std::size_t p95_index = (kSteps * 95u) / 100u;
  const double p95 = samples[p95_index];
  std::printf("sim_mood_thoughts perf: p95=%.3f ms/step, median=%.3f ms/step (%zu buffers)\n", p95,
              samples[kSteps / 2], kBuffers);
  REQUIRE(p95 < kBudgetMsPerStep);
}
