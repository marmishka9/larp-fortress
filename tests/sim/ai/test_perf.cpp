// tests/sim/ai/test_perf.cpp — бюджет M5-AI-01.
//
// Сценарий: 1000 жителей × 100 базовых тиков (20 Гц). utility AI решает на
// 0.5 Гц со сдвигом фаз (каждый житель — раз в 40 тиков), поэтому на тик
// приходится 25 решений, а не 1000. Снимок работ обновляется на границе окна
// решений (раз в 40 тиков), как в docs/PERFORMANCE.md §3/§8.
//
// Бюджет docs/PERFORMANCE.md §2 — 4 мс на «AI и выбор работ» (0.5 Гц, со
// сдвигом). В Debug допускаем 10 мс: -O0 и проверки границ заметно дороже.
// Проверяется p95, а не среднее: разовые промахи кеша не должны маскировать
// хвост.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "job_board.hpp"
#include "mood.hpp"
#include "needs.hpp"
#include "schedule.hpp"
#include "utility_ai.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

#if defined(NDEBUG)
constexpr double kBudgetMsPerTick = 4.0;
#else
constexpr double kBudgetMsPerTick = 10.0;
#endif

namespace {

nd::Vec3i tile(int x, int y = 0) {
  return nd::Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                   static_cast<std::int16_t>(0)};
}

} // namespace

TEST_CASE("sim_ai: 1000 residents x 100 ticks within rough AI budget", "[sim_ai][perf]") {
  constexpr std::size_t kResidents = 1000;
  constexpr std::size_t kTicks = 100;

  std::vector<nd::Needs> needs(kResidents);
  std::vector<nd::Mood> moods(kResidents);
  std::vector<nd::Personality> personalities(kResidents);
  std::vector<nd::Skills> skills(kResidents);
  std::vector<nd::Schedule> schedules(kResidents, nd::Schedule(nd::ScheduleBlock::Work));

  // Разные профили потребностей: часть жителей голодна/устала, часть — нет.
  for (std::size_t i = 0; i < kResidents; ++i) {
    const auto spread = static_cast<float>((i * 37u) % 101u);
    nd::set_need_value(needs[i], nd::NeedKind::Hunger, 100.0f - spread);
    nd::set_need_value(needs[i], nd::NeedKind::Thirst,
                       100.0f - static_cast<float>((i * 53u) % 101u));
    nd::set_need_value(needs[i], nd::NeedKind::Sleep,
                       100.0f - static_cast<float>((i * 29u) % 101u));
    nd::set_need_value(needs[i], nd::NeedKind::Social, static_cast<float>((i * 17u) % 101u));
    nd::set_need_value(needs[i], nd::NeedKind::Fun, static_cast<float>((i * 11u) % 101u));
    skills[i].set_level(nd::JobKind::Dig, static_cast<std::uint8_t>(i % 21u));
    skills[i].set_level(nd::JobKind::Haul, static_cast<std::uint8_t>((i * 3u) % 21u));
  }

  // Доска работ: 256 открытых работ всех видов, priority 1..5.
  nd::JobBoard board;
  constexpr std::uint32_t kJobs = 256;
  for (std::uint32_t i = 0; i < kJobs; ++i) {
    const auto kind = static_cast<nd::JobKind>(i % static_cast<std::uint32_t>(nd::JobKind::Count));
    const nd::JobId id = board.create(kind, tile(static_cast<int>(i % 16u)));
    nd::jobs_detail::set_priority(board, id, static_cast<std::uint8_t>(1u + i % 5u));
  }

  nd::UtilityAI ai(0x5EEDu);
  std::vector<double> samples(kTicks);

  std::uint64_t checksum = 0;
  std::size_t decisions = 0;

  for (std::size_t tick = 0; tick < kTicks; ++tick) {
    const auto start = std::chrono::steady_clock::now();

    if (tick % nd::UtilityAI::kDecisionIntervalTicks == 0) {
      ai.refresh_jobs(board, nd::JobRegion{}, 0, tick);
    }

    for (std::size_t i = 0; i < kResidents; ++i) {
      if (!nd::UtilityAI::decision_due(static_cast<std::uint32_t>(i), tick)) {
        continue;
      }
      nd::ResidentView view;
      view.id = static_cast<nd::EntityId>(i + 1u);
      view.needs = &needs[i];
      view.mood = &moods[i];
      view.personality = &personalities[i];
      view.skills = &skills[i];

      const nd::Decision decision = ai.decide(view, schedules[i], tick);
      checksum += static_cast<std::uint64_t>(decision.action) + 1u;
      ++decisions;
    }

    const auto end = std::chrono::steady_clock::now();
    samples[tick] = std::chrono::duration<double, std::milli>(end - start).count();
  }

  // 1000 жителей / 40 фаз × 100 тиков = 2500 решений; каждая фаза даёт 2 или 3
  // решения на жителя, суммарно ровно 2500.
  REQUIRE(decisions == (kResidents / nd::UtilityAI::kDecisionIntervalTicks) * kTicks);
  REQUIRE(checksum > 0);

  std::sort(samples.begin(), samples.end());
  const std::size_t p95_index = (kTicks * 95u) / 100u;
  const double p95 = samples[p95_index];
  std::printf("sim_ai perf: p95=%.3f ms/tick, median=%.3f ms/tick (%zu residents, %zu decisions)\n",
              p95, samples[kTicks / 2], kResidents, decisions);
  REQUIRE(p95 < kBudgetMsPerTick);
}
