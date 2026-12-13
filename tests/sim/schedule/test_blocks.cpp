// tests/sim/schedule/test_blocks.cpp — блоки, границы часов, дыры и
// пересечения (зона tests/sim/schedule/**).
//
// Покрытие:
//   * границы часа включительно/исключительно, переход через полночь, end=24;
//   * duration/covered_minutes и нормализация минут вне 0..1439;
//   * set_block отвергает часы вне диапазона, пустые блоки и чужие активности;
//   * пересечения разрешаются блоком с большим индексом слота, дыры дают Idle;
//   * validate/стандартные сутки/пустое расписание;
//   * fill_day совпадает с activity_at для всех 1440 минут.

#include <array>
#include <cstddef>
#include <cstdint>

#include "schedule_types.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

using nd::schedule::has_issue;
using nd::schedule::Schedule;
using nd::schedule::ScheduleActivity;
using nd::schedule::ScheduleBlock;
using nd::schedule::ScheduleIssue;

constexpr ScheduleActivity kSleep = ScheduleActivity::Sleep;
constexpr ScheduleActivity kWork = ScheduleActivity::Work;
constexpr ScheduleActivity kEat = ScheduleActivity::Eat;
constexpr ScheduleActivity kLeisure = ScheduleActivity::Leisure;
constexpr ScheduleActivity kIdle = ScheduleActivity::Idle;

} // namespace

TEST_CASE("schedule: block hour boundaries are half-open", "[schedule]") {
  const ScheduleBlock work{8, 17, kWork};
  REQUIRE(work.valid());
  REQUIRE(work.start_minute() == 480);
  REQUIRE(work.end_minute() == 1020);
  REQUIRE(work.duration_minutes() == 540);
  REQUIRE_FALSE(work.wraps_midnight());
  REQUIRE(work.contains_minute(480));  // 08:00 включительно
  REQUIRE(work.contains_minute(1019)); // 16:59
  REQUIRE_FALSE(work.contains_minute(479));
  REQUIRE_FALSE(work.contains_minute(1020)); // 17:00 уже не работа

  // end = 24 допустим: блок кончается ровно в полночь.
  const ScheduleBlock last = ScheduleBlock::hourly(23, kLeisure);
  REQUIRE(last.valid());
  REQUIRE(last.end_hour == 24);
  REQUIRE(last.duration_minutes() == 60);
  REQUIRE(last.contains_minute(23 * 60));
  REQUIRE(last.contains_minute(1439));
  REQUIRE_FALSE(last.contains_minute(0));

  // Полные сутки.
  const ScheduleBlock full{0, 24, kSleep};
  REQUIRE(full.valid());
  REQUIRE(full.duration_minutes() == 1440);
  REQUIRE(full.contains_minute(0));
  REQUIRE(full.contains_minute(1439));

  // Переход через полночь: 22..6.
  const ScheduleBlock night{22, 6, kSleep};
  REQUIRE(night.valid());
  REQUIRE(night.wraps_midnight());
  REQUIRE(night.duration_minutes() == 480);
  REQUIRE(night.contains_minute(22 * 60));
  REQUIRE(night.contains_minute(1439));
  REQUIRE(night.contains_minute(0));
  REQUIRE(night.contains_minute(6 * 60 - 1));
  REQUIRE_FALSE(night.contains_minute(6 * 60));
  REQUIRE_FALSE(night.contains_minute(21 * 60 + 59));

  // Минуты вне суток заворачиваются, а не отбрасываются.
  REQUIRE(night.contains_minute(-1));        // == 23:59
  REQUIRE(night.contains_minute(1440 + 60)); // == 01:00
}

TEST_CASE("schedule: set_block rejects invalid blocks", "[schedule]") {
  Schedule schedule;

  REQUIRE_FALSE(schedule.set_block(0, ScheduleBlock{24, 4, kWork}));
  REQUIRE_FALSE(schedule.set_block(0, ScheduleBlock{8, 25, kWork}));
  REQUIRE_FALSE(schedule.set_block(0, ScheduleBlock{8, 8, kWork}));
  REQUIRE_FALSE(schedule.set_block(0, ScheduleBlock{8, 17, static_cast<ScheduleActivity>(9)}));
  REQUIRE_FALSE(schedule.set_block(Schedule::kCapacity, ScheduleBlock{8, 17, kWork}));
  REQUIRE(schedule.empty());
  REQUIRE(schedule.count() == 0);

  REQUIRE(schedule.set_block(23, ScheduleBlock{23, 24, kLeisure}));
  REQUIRE(schedule.count() == 1);
  REQUIRE(schedule.has_block(23));
  REQUIRE_FALSE(schedule.has_block(0));
  REQUIRE(schedule.block(23).end_hour == 24);
  // Обращение вне диапазона даёт пустой блок, а не UB.
  REQUIRE(schedule.block(Schedule::kCapacity).empty());

  REQUIRE(schedule.set_block(0, ScheduleBlock{0, 8, kSleep}));
  REQUIRE(schedule.count() == 2);
  REQUIRE(schedule.remove_block(0));
  REQUIRE_FALSE(schedule.has_block(0));
  REQUIRE_FALSE(schedule.remove_block(Schedule::kCapacity));
  REQUIRE(schedule.count() == 1);

  schedule.clear();
  REQUIRE(schedule.empty());
  REQUIRE(schedule.activity_at(0) == kIdle);
  REQUIRE(schedule.activity_at(23 * 60) == kIdle);
}

TEST_CASE("schedule: overlaps resolve to the later slot", "[schedule]") {
  Schedule schedule;
  REQUIRE(schedule.set_block(0, ScheduleBlock{0, 24, kSleep}));
  REQUIRE(schedule.set_block(1, ScheduleBlock{8, 17, kWork}));

  REQUIRE(schedule.activity_at(7 * 60 + 59) == kSleep);
  REQUIRE(schedule.activity_at(8 * 60) == kWork);
  REQUIRE(schedule.activity_at(16 * 60 + 59) == kWork);
  REQUIRE(schedule.activity_at(17 * 60) == kSleep);

  const ScheduleIssue issues = schedule.validate();
  REQUIRE(has_issue(issues, ScheduleIssue::Overlap));
  REQUIRE_FALSE(has_issue(issues, ScheduleIssue::Gap));
  REQUIRE_FALSE(has_issue(issues, ScheduleIssue::NoBlocks));
  REQUIRE_FALSE(schedule.is_valid());
  REQUIRE(schedule.covered_minutes() == 1440);

  // Порядок слотов, а не порядок вызовов: сон в слоте 1 перекрывает работу.
  Schedule reversed;
  REQUIRE(reversed.set_block(0, ScheduleBlock{8, 17, kWork}));
  REQUIRE(reversed.set_block(1, ScheduleBlock{0, 24, kSleep}));
  REQUIRE(reversed.activity_at(9 * 60) == kSleep);

  // Явный Idle-блок тоже участвует в разрешении пересечений.
  Schedule explicit_idle;
  REQUIRE(explicit_idle.set_block(0, ScheduleBlock{0, 24, kSleep}));
  REQUIRE(explicit_idle.set_block(1, ScheduleBlock{9, 10, kIdle}));
  REQUIRE(explicit_idle.activity_at(9 * 60 + 30) == kIdle);
  REQUIRE(explicit_idle.activity_at(10 * 60) == kSleep);
}

TEST_CASE("schedule: gaps read as idle and are reported", "[schedule]") {
  Schedule schedule;
  REQUIRE(schedule.set_block(0, ScheduleBlock{8, 12, kWork}));

  REQUIRE(schedule.activity_at(7 * 60 + 59) == kIdle);
  REQUIRE(schedule.activity_at(8 * 60) == kWork);
  REQUIRE(schedule.activity_at(11 * 60 + 59) == kWork);
  REQUIRE(schedule.activity_at(12 * 60) == kIdle);
  REQUIRE(schedule.covered_minutes() == 4 * 60);

  const ScheduleIssue issues = schedule.validate();
  REQUIRE(has_issue(issues, ScheduleIssue::Gap));
  REQUIRE_FALSE(has_issue(issues, ScheduleIssue::Overlap));
  REQUIRE_FALSE(has_issue(issues, ScheduleIssue::NoBlocks));
  REQUIRE_FALSE(schedule.is_valid());
}

TEST_CASE("schedule: empty schedule is idle, not valid as a full-day program", "[schedule]") {
  const Schedule schedule;

  REQUIRE(schedule.empty());
  REQUIRE(schedule.count() == 0);
  REQUIRE(schedule.covered_minutes() == 0);
  REQUIRE(schedule.activity_at(0) == kIdle);
  REQUIRE(schedule.activity_at(12 * 60) == kIdle);
  REQUIRE(schedule.activity_at(1439) == kIdle);

  const ScheduleIssue issues = schedule.validate();
  REQUIRE(has_issue(issues, ScheduleIssue::NoBlocks));
  REQUIRE(has_issue(issues, ScheduleIssue::Gap));
  REQUIRE_FALSE(has_issue(issues, ScheduleIssue::Overlap));
  REQUIRE_FALSE(schedule.is_valid());
}

TEST_CASE("schedule: standard day covers sleep, work, eat and leisure", "[schedule]") {
  const Schedule schedule = Schedule::standard_day();

  REQUIRE(schedule.count() == 5);
  REQUIRE(schedule.covered_minutes() == 1440);
  REQUIRE(schedule.validate() == ScheduleIssue::None);
  REQUIRE(schedule.is_valid());

  REQUIRE(schedule.activity_at(23 * 60) == kSleep);
  REQUIRE(schedule.activity_at(6 * 60 + 59) == kSleep);
  REQUIRE(schedule.activity_at(7 * 60) == kEat);
  REQUIRE(schedule.activity_at(7 * 60 + 59) == kEat);
  REQUIRE(schedule.activity_at(8 * 60) == kWork);
  REQUIRE(schedule.activity_at(16 * 60 + 59) == kWork);
  REQUIRE(schedule.activity_at(17 * 60) == kEat);
  REQUIRE(schedule.activity_at(18 * 60) == kLeisure);
  REQUIRE(schedule.activity_at(22 * 60 + 59) == kLeisure);
  REQUIRE(schedule.activity_at(23 * 60) == kSleep);
}

TEST_CASE("schedule: activity_at wraps minutes and hours", "[schedule]") {
  const Schedule schedule = Schedule::standard_day();

  REQUIRE(schedule.activity_at(1440) == schedule.activity_at(0));
  REQUIRE(schedule.activity_at(-1) == schedule.activity_at(1439));
  REQUIRE(schedule.activity_at(-60) == schedule.activity_at(1380));
  REQUIRE(schedule.activity_at(1440 * 3 + 8 * 60) == kWork);
  REQUIRE(schedule.activity_at_hour(24) == schedule.activity_at_hour(0));
  REQUIRE(schedule.activity_at_hour(-1) == schedule.activity_at_hour(23));
  REQUIRE(schedule.activity_at_hour(8) == kWork);
}

TEST_CASE("schedule: fill_day matches activity_at for all minutes", "[schedule]") {
  const Schedule schedule = Schedule::standard_day();
  std::array<ScheduleActivity, nd::schedule::kMinutesPerDay> day{};
  schedule.fill_day(day.data());

  for (int minute = 0; minute < nd::schedule::kMinutesPerDay; ++minute) {
    REQUIRE(day[static_cast<std::size_t>(minute)] == schedule.activity_at(minute));
  }

  const Schedule empty;
  std::array<ScheduleActivity, nd::schedule::kMinutesPerDay> empty_day{};
  empty.fill_day(empty_day.data());
  for (const ScheduleActivity activity : empty_day) {
    REQUIRE(activity == kIdle);
  }
}
