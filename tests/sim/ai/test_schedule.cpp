// tests/sim/ai/test_schedule.cpp — тесты расписаний M5-AI-01
// (зона tests/sim/ai/**).
//
// Покрытие:
//   * дефолтный распорядок (сон 22..05, работа 08..16, отдых в остальное);
//   * границы часа и переход через игровые сутки (1200 тиков);
//   * set_block/set_all, зажим приоритета работ 1..5;
//   * тревога перекрывает программный блок, не затирая его;
//   * автозамены fallback_action для сна/работы/отдыха/тревоги.

#include "schedule.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

using nd::Schedule;
using nd::ScheduleBlock;

} // namespace

TEST_CASE("sim_ai: default schedule places sleep, work and rest", "[sim_ai][schedule]") {
  const Schedule schedule;

  REQUIRE(schedule.block_at_hour(0) == ScheduleBlock::Sleep);
  REQUIRE(schedule.block_at_hour(5) == ScheduleBlock::Sleep);
  REQUIRE(schedule.block_at_hour(7) == ScheduleBlock::Rest);
  REQUIRE(schedule.block_at_hour(8) == ScheduleBlock::Work);
  REQUIRE(schedule.block_at_hour(16) == ScheduleBlock::Work);
  REQUIRE(schedule.block_at_hour(17) == ScheduleBlock::Rest);
  REQUIRE(schedule.block_at_hour(21) == ScheduleBlock::Rest);
  REQUIRE(schedule.block_at_hour(22) == ScheduleBlock::Sleep);
  REQUIRE(schedule.block_at_hour(23) == ScheduleBlock::Sleep);

  REQUIRE(schedule.work_priority() == Schedule::kMaxWorkPriority);
  REQUIRE_FALSE(schedule.alarm());
}

TEST_CASE("sim_ai: schedule maps ticks to hours and wraps the day", "[sim_ai][schedule]") {
  const Schedule schedule;

  REQUIRE(Schedule::kTicksPerDay == 1200);
  REQUIRE(Schedule::kTicksPerHour == 50);

  REQUIRE(schedule.block_at(0) == ScheduleBlock::Sleep);    // hour 0
  REQUIRE(schedule.block_at(299) == ScheduleBlock::Sleep);  // hour 5, 5.98h
  REQUIRE(schedule.block_at(300) == ScheduleBlock::Rest);   // hour 6
  REQUIRE(schedule.block_at(349) == ScheduleBlock::Rest);   // 6.98h, hour 6
  REQUIRE(schedule.block_at(350) == ScheduleBlock::Rest);   // hour 7
  REQUIRE(schedule.block_at(399) == ScheduleBlock::Rest);   // 7.98h
  REQUIRE(schedule.block_at(400) == ScheduleBlock::Work);   // hour 8
  REQUIRE(schedule.block_at(849) == ScheduleBlock::Work);   // 16.98h
  REQUIRE(schedule.block_at(850) == ScheduleBlock::Rest);   // hour 17
  REQUIRE(schedule.block_at(1099) == ScheduleBlock::Rest);  // 21.98h
  REQUIRE(schedule.block_at(1100) == ScheduleBlock::Sleep); // hour 22
  REQUIRE(schedule.block_at(1199) == ScheduleBlock::Sleep); // hour 23

  // Следующие сутки начинаются с того же расписания.
  REQUIRE(schedule.block_at(1200) == ScheduleBlock::Sleep);
  REQUIRE(schedule.block_at(1200 + 400) == ScheduleBlock::Work);
}

TEST_CASE("sim_ai: set_block/set_all replace hours and ignore invalid hours",
          "[sim_ai][schedule]") {
  Schedule schedule(ScheduleBlock::Rest);
  for (std::uint32_t hour = 0; hour < Schedule::kHoursPerDay; ++hour) {
    REQUIRE(schedule.block_at_hour(hour) == ScheduleBlock::Rest);
  }

  schedule.set_block(3, ScheduleBlock::Work);
  REQUIRE(schedule.block_at_hour(3) == ScheduleBlock::Work);
  REQUIRE(schedule.block_at_hour(4) == ScheduleBlock::Rest);

  // Некорректный час игнорируется set_block; block_at_hour заворачивает.
  schedule.set_block(24, ScheduleBlock::Sleep);
  schedule.set_block(100, ScheduleBlock::Sleep);
  REQUIRE(schedule.block_at_hour(0) == ScheduleBlock::Rest);
  REQUIRE(schedule.block_at_hour(24) == ScheduleBlock::Rest);

  schedule.set_all(ScheduleBlock::Work);
  for (std::uint32_t hour = 0; hour < Schedule::kHoursPerDay; ++hour) {
    REQUIRE(schedule.block_at_hour(hour) == ScheduleBlock::Work);
  }
}

TEST_CASE("sim_ai: work priority clamps to 1..5", "[sim_ai][schedule]") {
  Schedule schedule;

  schedule.set_work_priority(0);
  REQUIRE(schedule.work_priority() == 1);
  schedule.set_work_priority(255);
  REQUIRE(schedule.work_priority() == 5);
  schedule.set_work_priority(3);
  REQUIRE(schedule.work_priority() == 3);
}

TEST_CASE("sim_ai: alarm overrides the effective block without erasing it", "[sim_ai][schedule]") {
  Schedule schedule(ScheduleBlock::Rest);
  schedule.set_block(9, ScheduleBlock::Work);

  REQUIRE(schedule.block_at_hour(9) == ScheduleBlock::Work);
  REQUIRE_FALSE(schedule.alarm());

  schedule.set_alarm(true);
  REQUIRE(schedule.alarm());
  REQUIRE(schedule.effective_block(9 * Schedule::kTicksPerHour) == ScheduleBlock::Alarm);
  REQUIRE(schedule.block_at_hour(9) == ScheduleBlock::Work);
  REQUIRE_FALSE(schedule.is_work_time(9 * Schedule::kTicksPerHour));

  schedule.set_alarm(false);
  REQUIRE(schedule.effective_block(9 * Schedule::kTicksPerHour) == ScheduleBlock::Work);
  REQUIRE(schedule.is_work_time(9 * Schedule::kTicksPerHour));
}

TEST_CASE("sim_ai: fallback_action follows SPEC auto-replacements", "[sim_ai][schedule]") {
  const Schedule sleep(ScheduleBlock::Sleep);
  const Schedule work(ScheduleBlock::Work);
  const Schedule rest(ScheduleBlock::Rest);
  Schedule alarm(ScheduleBlock::Rest);
  alarm.set_alarm(true);

  REQUIRE(sleep.fallback_action(0) == nd::ActionKind::Sleep);
  REQUIRE(work.fallback_action(0) == nd::ActionKind::Social);
  REQUIRE(rest.fallback_action(0) == nd::ActionKind::Social);
  REQUIRE(alarm.fallback_action(0) == nd::ActionKind::Work);
}
