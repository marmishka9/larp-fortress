// tests/sim/schedule/test_shifts.cpp — смены, приоритеты и сезонная поправка
// (зона tests/sim/schedule/**).
//
// Покрытие:
//   * окна смен день/ночь/вечер, включая переход через полночь;
//   * приоритеты активностей 1..5 и их зажим; ночная смена поднимает сон;
//   * сезонная поправка сдвигает окно целиком (лето -1 ч, зима +1 ч);
//   * from_shift/apply_shift дают полные сутки без дыр и пересечений;
//   * Shift::Count и неизвестные значения трактуются как дневная смена.

#include <cstdint>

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
using nd::schedule::Schedule;
using nd::schedule::ScheduleActivity;
using nd::schedule::ScheduleIssue;
using nd::schedule::Shift;
using nd::schedule::shift_profile;
using nd::schedule::shift_window;
using nd::schedule::ShiftProfile;
using nd::schedule::ShiftWindow;

constexpr ScheduleActivity kSleep = ScheduleActivity::Sleep;
constexpr ScheduleActivity kWork = ScheduleActivity::Work;
constexpr ScheduleActivity kEat = ScheduleActivity::Eat;
constexpr ScheduleActivity kLeisure = ScheduleActivity::Leisure;
constexpr ScheduleActivity kIdle = ScheduleActivity::Idle;

constexpr SeasonMask kNoSeason = 0;
constexpr SeasonMask kSummer = static_cast<SeasonMask>(SeasonFlag::Summer);
constexpr SeasonMask kWinter = static_cast<SeasonMask>(SeasonFlag::Winter);

} // namespace

TEST_CASE("schedule: shift profiles define work windows and priorities", "[schedule]") {
  const ShiftProfile day = shift_profile(Shift::Day);
  REQUIRE(day.shift == Shift::Day);
  REQUIRE(day.work_start_hour == 8);
  REQUIRE(day.work_end_hour == 17);
  REQUIRE(day.priorities.priority(kWork) == 1);
  REQUIRE(day.priorities.priority(kEat) == 2);
  REQUIRE(day.priorities.priority(kLeisure) == 3);
  REQUIRE(day.priorities.priority(kSleep) == 4);
  REQUIRE(day.priorities.priority(kIdle) == 5);

  const ShiftProfile night = shift_profile(Shift::Night);
  REQUIRE(night.shift == Shift::Night);
  REQUIRE(night.work_start_hour == 22);
  REQUIRE(night.work_end_hour == 6);
  REQUIRE(night.priorities.priority(kWork) == 1);
  // Ночная смена поднимает сон выше отдыха — это и есть разница приоритетов.
  REQUIRE(night.priorities.priority(kSleep) < day.priorities.priority(kSleep));
  REQUIRE(night.priorities.priority(kSleep) < night.priorities.priority(kLeisure));

  const ShiftProfile evening = shift_profile(Shift::Evening);
  REQUIRE(evening.shift == Shift::Evening);
  REQUIRE(evening.work_start_hour == 16);
  REQUIRE(evening.work_end_hour == 24);

  // Неизвестная смена не оставляет расписание без окна работы.
  const ShiftProfile fallback = shift_profile(Shift::Count);
  REQUIRE(fallback.shift == Shift::Day);
  REQUIRE(fallback.work_start_hour == day.work_start_hour);
}

TEST_CASE("schedule: activity priorities clamp to 1..5", "[schedule]") {
  ActivityPriorities priorities;
  REQUIRE(priorities.priority(kWork) == 5);

  priorities.set_priority(kWork, 0);
  REQUIRE(priorities.priority(kWork) == 1);
  priorities.set_priority(kWork, 255);
  REQUIRE(priorities.priority(kWork) == 5);
  priorities.set_priority(kWork, 3);
  REQUIRE(priorities.priority(kWork) == 3);

  priorities.set_priority(kSleep, 1);
  REQUIRE(priorities.priority(kSleep) == 1);
  // Count и значения вне перечисления не трогают таблицу.
  priorities.set_priority(ScheduleActivity::Count, 1);
  REQUIRE(priorities.priority(ScheduleActivity::Count) == 5);
  REQUIRE(priorities.priority(kWork) == 3);
}

TEST_CASE("schedule: seasonal correction shifts the work window", "[schedule]") {
  REQUIRE(nd::schedule::season_work_offset_hours(kNoSeason) == 0);
  REQUIRE(nd::schedule::season_work_offset_hours(kSummer) == -1);
  REQUIRE(nd::schedule::season_work_offset_hours(kWinter) == 1);
  // Комбинация сезонов не даёт однозначной поправки.
  REQUIRE(nd::schedule::season_work_offset_hours(kSummer |
                                                 static_cast<SeasonMask>(SeasonFlag::Autumn)) == 0);
  REQUIRE(nd::schedule::season_work_offset_hours(kWinter |
                                                 static_cast<SeasonMask>(SeasonFlag::Spring)) == 0);

  const ShiftWindow day_spring = shift_window(Shift::Day, kNoSeason);
  REQUIRE(day_spring.start_hour == 8);
  REQUIRE(day_spring.end_hour == 17);
  const ShiftWindow day_summer = shift_window(Shift::Day, kSummer);
  REQUIRE(day_summer.start_hour == 7);
  REQUIRE(day_summer.end_hour == 16);
  const ShiftWindow day_winter = shift_window(Shift::Day, kWinter);
  REQUIRE(day_winter.start_hour == 9);
  REQUIRE(day_winter.end_hour == 18);

  // Длина окна сохраняется при переходе через полночь.
  const ShiftWindow night_spring = shift_window(Shift::Night, kNoSeason);
  REQUIRE(night_spring.start_hour == 22);
  REQUIRE(night_spring.end_hour == 6);
  const ShiftWindow night_summer = shift_window(Shift::Night, kSummer);
  REQUIRE(night_summer.start_hour == 21);
  REQUIRE(night_summer.end_hour == 5);
  const ShiftWindow night_winter = shift_window(Shift::Night, kWinter);
  REQUIRE(night_winter.start_hour == 23);
  REQUIRE(night_winter.end_hour == 7);

  // Вечерняя смена заканчивается в полночь; после поправки окно заворачивается.
  const ShiftWindow evening_spring = shift_window(Shift::Evening, kNoSeason);
  REQUIRE(evening_spring.start_hour == 16);
  REQUIRE(evening_spring.end_hour == 0);
  const ShiftWindow evening_summer = shift_window(Shift::Evening, kSummer);
  REQUIRE(evening_summer.start_hour == 15);
  REQUIRE(evening_summer.end_hour == 23);
  const ShiftWindow evening_winter = shift_window(Shift::Evening, kWinter);
  REQUIRE(evening_winter.start_hour == 17);
  REQUIRE(evening_winter.end_hour == 1);
}

TEST_CASE("schedule: from_shift builds a full day of work and sleep", "[schedule]") {
  const Schedule day = Schedule::from_shift(Shift::Day);
  REQUIRE(day.count() == 2);
  REQUIRE(day.covered_minutes() == 1440);
  REQUIRE(day.validate() == ScheduleIssue::None);
  REQUIRE(day.activity_at(7 * 60 + 59) == kSleep);
  REQUIRE(day.activity_at(8 * 60) == kWork);
  REQUIRE(day.activity_at(16 * 60 + 59) == kWork);
  REQUIRE(day.activity_at(17 * 60) == kSleep);

  const Schedule night = Schedule::from_shift(Shift::Night);
  REQUIRE(night.count() == 2);
  REQUIRE(night.covered_minutes() == 1440);
  REQUIRE(night.is_valid());
  REQUIRE(night.activity_at(21 * 60 + 59) == kSleep);
  REQUIRE(night.activity_at(22 * 60) == kWork);
  REQUIRE(night.activity_at(5 * 60 + 59) == kWork);
  REQUIRE(night.activity_at(6 * 60) == kSleep);
  REQUIRE(night.activity_at(12 * 60) == kSleep);

  const Schedule evening = Schedule::from_shift(Shift::Evening);
  REQUIRE(evening.is_valid());
  REQUIRE(evening.activity_at(15 * 60 + 59) == kSleep);
  REQUIRE(evening.activity_at(16 * 60) == kWork);
  REQUIRE(evening.activity_at(23 * 60 + 59) == kWork);
  REQUIRE(evening.activity_at(0) == kSleep);
}

TEST_CASE("schedule: seasonal shift moves work inside from_shift", "[schedule]") {
  const Schedule summer = Schedule::from_shift(Shift::Day, kSummer);
  REQUIRE(summer.is_valid());
  REQUIRE(summer.activity_at(7 * 60) == kWork);
  REQUIRE(summer.activity_at(15 * 60 + 59) == kWork);
  REQUIRE(summer.activity_at(16 * 60) == kSleep);

  const Schedule winter = Schedule::from_shift(Shift::Day, kWinter);
  REQUIRE(winter.is_valid());
  REQUIRE(winter.activity_at(8 * 60 + 59) == kSleep);
  REQUIRE(winter.activity_at(9 * 60) == kWork);
  REQUIRE(winter.activity_at(17 * 60 + 59) == kWork);
  REQUIRE(winter.activity_at(18 * 60) == kSleep);
}

TEST_CASE("schedule: apply_shift replaces the previous program", "[schedule]") {
  Schedule schedule = Schedule::standard_day();
  REQUIRE(schedule.count() == 5);

  schedule.apply_shift(Shift::Night);
  REQUIRE(schedule.count() == 2);
  REQUIRE(schedule.validate() == ScheduleIssue::None);
  REQUIRE(schedule.activity_at(0) == kWork);
  REQUIRE(schedule.activity_at(8 * 60) == kSleep);
  REQUIRE(schedule.activity_at(22 * 60) == kWork);

  schedule.apply_shift(Shift::Day, kWinter);
  REQUIRE(schedule.activity_at(8 * 60) == kSleep);
  REQUIRE(schedule.activity_at(9 * 60) == kWork);

  // Блоки прежней программы не остались в слотах.
  for (std::size_t slot = 2; slot < Schedule::kCapacity; ++slot) {
    REQUIRE_FALSE(schedule.has_block(slot));
  }
}
