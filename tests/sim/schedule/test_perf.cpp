// tests/sim/schedule/test_perf.cpp — бюджеты M5-SCHEDULE-01 и M43-SCHEDULE-02.
//
// Сценарий: 1000 жителей × 1440 минут суток. Пакетный путь fill_day — это
// штатный способ AI-планирования: расписание строится один раз, затем на
// сутки заполняется таблица активностей (один вызов на жителя). Одиночный
// activity_at остаётся для точечных запросов, но 1.44 млн вызовов в Debug
// съедают бюджет на накладных расходах вызова, а не на логике.
//
// Второй сценарий — тот же батч с сезонной поправкой и разрешением
// пересечений по приоритету: M43-SCHEDULE-02 не должен удорожать суточный
// путь. Оба сценария укладываются в 2 мс Debug.
//
// Меряем CPU-время (std::clock), а не wall clock: параллельный ctest иначе
// приписывает модулю ожидание планировщика ОС. Берём лучший из трёх прогонов:
// min устойчив к чужой нагрузке, но ловит регрессии модуля.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <vector>

#include "contracts/data.hpp"
#include "schedule_types.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

using nd::SeasonFlag;
using nd::SeasonMask;
using nd::schedule::ActivityPriorities;
using nd::schedule::ActivityQuery;
using nd::schedule::assign_shift;
using nd::schedule::OverlapPolicy;
using nd::schedule::Schedule;
using nd::schedule::ScheduleActivity;
using nd::schedule::ScheduleBlock;
using nd::schedule::Shift;
using nd::schedule::shift_profile;

constexpr std::size_t kResidents = 1000;
constexpr int kRuns = 3;
constexpr SeasonMask kNoSeason = 0;
constexpr SeasonMask kSummer = static_cast<SeasonMask>(SeasonFlag::Summer);
constexpr SeasonMask kWinter = static_cast<SeasonMask>(SeasonFlag::Winter);

std::vector<Schedule> make_schedules() {
  std::vector<Schedule> schedules(kResidents);
  constexpr std::array<Shift, 3> kShifts = {Shift::Day, Shift::Night, Shift::Evening};
  for (std::size_t i = 0; i < schedules.size(); ++i) {
    SeasonMask season = kNoSeason;
    if (i % 5 == 0) {
      season = kSummer;
    } else if (i % 7 == 0) {
      season = kWinter;
    }
    schedules[i] = Schedule::from_shift(kShifts[i % kShifts.size()], season);
  }
  return schedules;
}

} // namespace

TEST_CASE("schedule: 1000 residents x 1440 minutes within Debug budget", "[schedule][perf]") {
  std::vector<Schedule> schedules = make_schedules();
  std::array<ScheduleActivity, nd::schedule::kMinutesPerDay> day{};

  // Прогрев вне замера.
  std::uint64_t warmup = 0;
  for (const Schedule& schedule : schedules) {
    schedule.fill_day(day.data());
    warmup += static_cast<std::uint8_t>(day[static_cast<std::size_t>(kResidents % 1440)]);
  }
  REQUIRE(warmup > 0);

  double best_ms = 0.0;
  for (int run = 0; run < kRuns; ++run) {
    const std::clock_t cpu_start = std::clock();
    std::uint64_t checksum = 0;
    for (std::size_t i = 0; i < schedules.size(); ++i) {
      schedules[i].fill_day(day.data());
      checksum += static_cast<std::uint8_t>(day[(i * 37) % 1440]);
    }
    const std::clock_t cpu_finish = std::clock();
    const double elapsed_ms =
        1000.0 * static_cast<double>(cpu_finish - cpu_start) / static_cast<double>(CLOCKS_PER_SEC);

    // Результат обязан зависеть от расписаний, иначе замер можно выкинуть.
    REQUIRE(checksum > 0);
    if (run == 0 || elapsed_ms < best_ms) {
      best_ms = elapsed_ms;
    }
  }

  std::printf("sim_schedule perf: %zu residents x 1440 minutes, best = %.3f ms (fill_day)\n",
              kResidents, best_ms);

#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  // Санитайзеры замедляют в несколько раз: бюджеты в ASan ослаблены.
  constexpr double kBudgetMs = 20.0;
#else
  constexpr double kBudgetMs = 2.0;
#endif
  std::printf("sim_schedule perf: budget = %.1f ms\n", kBudgetMs);
  REQUIRE(best_ms < kBudgetMs);
}

TEST_CASE("schedule: 1000 residents seasonal priority fill within Debug budget",
          "[schedule][perf]") {
  std::vector<Schedule> schedules = make_schedules();
  const ActivityPriorities priorities = shift_profile(Shift::Day).priorities;

  ActivityQuery query;
  query.season = kSummer;
  query.overlap = OverlapPolicy::HigherPriority;
  query.priorities = &priorities;

  std::array<ScheduleActivity, nd::schedule::kMinutesPerDay> day{};

  // Прогрев вне замера.
  std::uint64_t warmup = 0;
  for (const Schedule& schedule : schedules) {
    schedule.fill_day(day.data(), query);
    warmup += static_cast<std::uint8_t>(day[static_cast<std::size_t>(kResidents % 1440)]);
  }
  REQUIRE(warmup > 0);

  double best_ms = 0.0;
  for (int run = 0; run < kRuns; ++run) {
    const std::clock_t cpu_start = std::clock();
    std::uint64_t checksum = 0;
    for (std::size_t i = 0; i < schedules.size(); ++i) {
      schedules[i].fill_day(day.data(), query);
      checksum += static_cast<std::uint8_t>(day[(i * 37) % 1440]);
    }
    const std::clock_t cpu_finish = std::clock();
    const double elapsed_ms =
        1000.0 * static_cast<double>(cpu_finish - cpu_start) / static_cast<double>(CLOCKS_PER_SEC);

    REQUIRE(checksum > 0);
    if (run == 0 || elapsed_ms < best_ms) {
      best_ms = elapsed_ms;
    }
  }

  std::printf("sim_schedule perf: %zu residents seasonal+priority, best = %.3f ms (fill_day)\n",
              kResidents, best_ms);

#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  constexpr double kBudgetMs = 20.0;
#else
  constexpr double kBudgetMs = 2.0;
#endif
  std::printf("sim_schedule perf: budget = %.1f ms (seasonal+priority)\n", kBudgetMs);
  REQUIRE(best_ms < kBudgetMs);
}

TEST_CASE("schedule: 1000 residents assigned shifts seasonal priority fill within Debug budget",
          "[schedule][perf]") {
  // Реальный путь интегратора: расписания собираются через assign_shift по
  // профилю смены (5 блоков), а не через from_shift (2 блока).
  std::vector<Schedule> schedules(kResidents);
  constexpr std::array<Shift, 3> kShifts = {Shift::Day, Shift::Night, Shift::Evening};
  for (std::size_t i = 0; i < schedules.size(); ++i) {
    assign_shift(schedules[i], shift_profile(kShifts[i % kShifts.size()]));
  }
  for (const Schedule& schedule : schedules) {
    REQUIRE(schedule.count() == 5);
  }

  const ActivityPriorities priorities = shift_profile(Shift::Day).priorities;
  ActivityQuery query;
  query.season = kSummer;
  query.overlap = OverlapPolicy::HigherPriority;
  query.priorities = &priorities;

  std::array<ScheduleActivity, nd::schedule::kMinutesPerDay> day{};

  // Прогрев вне замера.
  std::uint64_t warmup = 0;
  for (const Schedule& schedule : schedules) {
    schedule.fill_day(day.data(), query);
    warmup += static_cast<std::uint8_t>(day[static_cast<std::size_t>(kResidents % 1440)]);
  }
  REQUIRE(warmup > 0);

  double best_ms = 0.0;
  for (int run = 0; run < kRuns; ++run) {
    const std::clock_t cpu_start = std::clock();
    std::uint64_t checksum = 0;
    for (std::size_t i = 0; i < schedules.size(); ++i) {
      schedules[i].fill_day(day.data(), query);
      checksum += static_cast<std::uint8_t>(day[(i * 37) % 1440]);
    }
    const std::clock_t cpu_finish = std::clock();
    const double elapsed_ms =
        1000.0 * static_cast<double>(cpu_finish - cpu_start) / static_cast<double>(CLOCKS_PER_SEC);

    REQUIRE(checksum > 0);
    if (run == 0 || elapsed_ms < best_ms) {
      best_ms = elapsed_ms;
    }
  }

  std::printf(
      "sim_schedule perf: %zu residents assign_shift(5 blocks), best = %.3f ms (fill_day)\n",
      kResidents, best_ms);

#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  constexpr double kBudgetMs = 20.0;
#else
  constexpr double kBudgetMs = 2.0;
#endif
  std::printf("sim_schedule perf: budget = %.1f ms (assign_shift 5 blocks)\n", kBudgetMs);
  REQUIRE(best_ms < kBudgetMs);
}

TEST_CASE("schedule: 1000 residents 24-block worst case within Debug budget", "[schedule][perf]") {
  // Worst-case по ёмкости расписания: 24 часовых блока (kMaxBlocks), каждый в
  // своём слоте. Расписание валидно и покрывает сутки без дыр и пересечений.
  std::vector<Schedule> schedules(kResidents);
  constexpr std::array<ScheduleActivity, 4> kCycle = {ScheduleActivity::Sleep,
                                                      ScheduleActivity::Work, ScheduleActivity::Eat,
                                                      ScheduleActivity::Leisure};
  for (std::size_t i = 0; i < schedules.size(); ++i) {
    Schedule& schedule = schedules[i];
    for (std::size_t slot = 0; slot < nd::schedule::kMaxBlocks; ++slot) {
      const auto hour = static_cast<std::uint8_t>((slot + i) % 24);
      REQUIRE(schedule.set_block(slot, ScheduleBlock{hour, static_cast<std::uint8_t>(hour + 1u),
                                                     kCycle[(slot + i) % kCycle.size()]}));
    }
    REQUIRE(schedule.count() == nd::schedule::kMaxBlocks);
  }

  const ActivityPriorities priorities = shift_profile(Shift::Day).priorities;
  ActivityQuery query;
  query.season = kWinter;
  query.overlap = OverlapPolicy::HigherPriority;
  query.priorities = &priorities;

  std::array<ScheduleActivity, nd::schedule::kMinutesPerDay> day{};

  std::uint64_t warmup = 0;
  for (const Schedule& schedule : schedules) {
    schedule.fill_day(day.data(), query);
    warmup += static_cast<std::uint8_t>(day[static_cast<std::size_t>(kResidents % 1440)]);
  }
  REQUIRE(warmup > 0);

  double best_ms = 0.0;
  for (int run = 0; run < kRuns; ++run) {
    const std::clock_t cpu_start = std::clock();
    std::uint64_t checksum = 0;
    for (std::size_t i = 0; i < schedules.size(); ++i) {
      schedules[i].fill_day(day.data(), query);
      checksum += static_cast<std::uint8_t>(day[(i * 37) % 1440]);
    }
    const std::clock_t cpu_finish = std::clock();
    const double elapsed_ms =
        1000.0 * static_cast<double>(cpu_finish - cpu_start) / static_cast<double>(CLOCKS_PER_SEC);

    REQUIRE(checksum > 0);
    if (run == 0 || elapsed_ms < best_ms) {
      best_ms = elapsed_ms;
    }
  }

  std::printf("sim_schedule perf: %zu residents 24 blocks worst case, best = %.3f ms (fill_day)\n",
              kResidents, best_ms);

#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  constexpr double kBudgetMs = 20.0;
#else
  constexpr double kBudgetMs = 2.0;
#endif
  std::printf("sim_schedule perf: budget = %.1f ms (24 blocks)\n", kBudgetMs);
  REQUIRE(best_ms < kBudgetMs);
}
