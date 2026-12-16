// tests/sim/schedule/test_assign.cpp — assign_shift, сезонные запросы и
// приоритеты пересечений (M43-SCHEDULE-02, зона tests/sim/schedule/**).
//
// Покрытие:
//   * assign_shift раскладывает Work/Eat/Sleep/Leisure на все 24 часа без дыр и
//     пересечений для дневной, вечерней и ночной смен;
//   * ночная смена идёт через полночь: работа в 23:59 и 00:00, еда на стыке;
//   * канонический сезонный путь ActivityQuery::season вращает программу
//     assign_shift; запрос совпадает с сезонной программой from_shift;
//   * HigherPriority разрешает пересечения по приоритету, при равенстве — по
//     слоту; LaterSlot сохраняет прежнее поведение;
//   * fill_day(query) совпадает с activity_at(query) для всех 1440 минут;
//   * вырожденные окна (полные сутки, короткая смена) не оставляют дыр.

#include <array>
#include <cstddef>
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
using nd::schedule::ActivityQuery;
using nd::schedule::assign_shift;
using nd::schedule::kMinutesPerDay;
using nd::schedule::OverlapPolicy;
using nd::schedule::Schedule;
using nd::schedule::ScheduleActivity;
using nd::schedule::ScheduleBlock;
using nd::schedule::ScheduleIssue;
using nd::schedule::season_work_offset_hours;
using nd::schedule::Shift;
using nd::schedule::shift_profile;
using nd::schedule::shift_window;
using nd::schedule::ShiftProfile;

constexpr ScheduleActivity kSleep = ScheduleActivity::Sleep;
constexpr ScheduleActivity kWork = ScheduleActivity::Work;
constexpr ScheduleActivity kEat = ScheduleActivity::Eat;
constexpr ScheduleActivity kLeisure = ScheduleActivity::Leisure;

constexpr SeasonMask kNoSeason = 0;
constexpr SeasonMask kSummer = static_cast<SeasonMask>(SeasonFlag::Summer);
constexpr SeasonMask kWinter = static_cast<SeasonMask>(SeasonFlag::Winter);

constexpr SeasonMask kSeasons[] = {kSummer, kWinter};

void require_same_day(const Schedule& lhs, const Schedule& rhs) {
  std::array<ScheduleActivity, kMinutesPerDay> left{};
  std::array<ScheduleActivity, kMinutesPerDay> right{};
  lhs.fill_day(left.data());
  rhs.fill_day(right.data());
  for (int minute = 0; minute < kMinutesPerDay; ++minute) {
    REQUIRE(left[static_cast<std::size_t>(minute)] == right[static_cast<std::size_t>(minute)]);
  }
}

// Сколько минут суток занято каждой активностью: гарантия, что assign_shift
// действительно выдаёт все четыре блока, а не только работу и сон.
std::array<int, 5> activity_minutes(const Schedule& schedule) {
  std::array<int, 5> minutes{};
  for (int minute = 0; minute < kMinutesPerDay; ++minute) {
    const auto index = static_cast<std::size_t>(schedule.activity_at(minute));
    ++minutes[index];
  }
  return minutes;
}

} // namespace

TEST_CASE("schedule: assign_shift day equals the standard day", "[schedule][assign]") {
  Schedule schedule;
  assign_shift(schedule, shift_profile(Shift::Day));

  REQUIRE(schedule.count() == Schedule::standard_day().count());
  REQUIRE(schedule.covered_minutes() == kMinutesPerDay);
  REQUIRE(schedule.validate() == ScheduleIssue::None);
  require_same_day(schedule, Schedule::standard_day());
}

TEST_CASE("schedule: assign_shift fills every activity for each shift", "[schedule][assign]") {
  constexpr Shift kShifts[] = {Shift::Day, Shift::Evening, Shift::Night};
  for (const Shift shift : kShifts) {
    Schedule schedule;
    assign_shift(schedule, shift_profile(shift));

    REQUIRE(schedule.covered_minutes() == kMinutesPerDay);
    REQUIRE(schedule.validate() == ScheduleIssue::None);
    REQUIRE(schedule.count() <= Schedule::kCapacity);

    const std::array<int, 5> minutes = activity_minutes(schedule);
    REQUIRE(minutes[static_cast<std::size_t>(kWork)] > 0);
    REQUIRE(minutes[static_cast<std::size_t>(kEat)] > 0);
    REQUIRE(minutes[static_cast<std::size_t>(kSleep)] > 0);
    REQUIRE(minutes[static_cast<std::size_t>(kLeisure)] > 0);

    // Границы окна работы одинаковы для профиля и готовой программы.
    const auto window = shift_window(shift, kNoSeason);
    const int start = static_cast<int>(window.start_hour) * 60;
    const int end = static_cast<int>(window.end_hour) * 60;
    REQUIRE(schedule.activity_at(start) == kWork);
    REQUIRE(schedule.activity_at(end - 1) == kWork);
    // Час перед сменой и час после неё — еда.
    REQUIRE(schedule.activity_at(start - 1) == kEat);
    REQUIRE(schedule.activity_at(end) == kEat);
  }
}

TEST_CASE("schedule: night shift crosses midnight with meals on both sides", "[schedule][assign]") {
  Schedule night;
  assign_shift(night, shift_profile(Shift::Night));

  REQUIRE(night.count() == 5);
  REQUIRE(night.validate() == ScheduleIssue::None);

  REQUIRE(night.activity_at(22 * 60) == kWork);
  REQUIRE(night.activity_at(23 * 60 + 59) == kWork);
  REQUIRE(night.activity_at(0) == kWork);
  REQUIRE(night.activity_at(5 * 60 + 59) == kWork);
  REQUIRE(night.activity_at(6 * 60) == kEat);
  REQUIRE(night.activity_at(6 * 60 + 59) == kEat);
  REQUIRE(night.activity_at(7 * 60) == kSleep);
  REQUIRE(night.activity_at(10 * 60) == kSleep);
  REQUIRE(night.activity_at(15 * 60) == kLeisure);
  REQUIRE(night.activity_at(20 * 60 + 59) == kLeisure);
  REQUIRE(night.activity_at(21 * 60) == kEat);
}

TEST_CASE("schedule: evening shift works until midnight and sleeps before noon",
          "[schedule][assign]") {
  Schedule evening;
  assign_shift(evening, shift_profile(Shift::Evening));

  REQUIRE(evening.count() == 5);
  REQUIRE(evening.validate() == ScheduleIssue::None);
  REQUIRE(evening.activity_at(16 * 60) == kWork);
  REQUIRE(evening.activity_at(23 * 60 + 59) == kWork);
  REQUIRE(evening.activity_at(0) == kEat);
  REQUIRE(evening.activity_at(0 * 60 + 59) == kEat);
  REQUIRE(evening.activity_at(1 * 60) == kLeisure);
  REQUIRE(evening.activity_at(7 * 60) == kSleep);
  REQUIRE(evening.activity_at(14 * 60 + 59) == kSleep);
  REQUIRE(evening.activity_at(15 * 60) == kEat);
}

TEST_CASE("schedule: seasonal query rotates the assigned program", "[schedule][assign][season]") {
  constexpr Shift kShifts[] = {Shift::Day, Shift::Evening, Shift::Night};
  for (const Shift shift : kShifts) {
    Schedule plain;
    assign_shift(plain, shift_profile(shift));
    REQUIRE(plain.validate() == ScheduleIssue::None);
    REQUIRE(plain.covered_minutes() == kMinutesPerDay);

    const ActivityPriorities priorities = shift_profile(shift).priorities;
    for (const SeasonMask season : kSeasons) {
      // Канонический путь сезона: per-query поправка вращает базовую
      // программу assign_shift на offset часов. Приоритетный запрос на
      // расписании без пересечений обязан дать тот же результат.
      const int offset_minutes = season_work_offset_hours(season) * 60;
      ActivityQuery query;
      query.season = season;
      query.overlap = OverlapPolicy::HigherPriority;
      query.priorities = &priorities;

      std::array<ScheduleActivity, kMinutesPerDay> day{};
      plain.fill_day(day.data(), query);
      for (int minute = 0; minute < kMinutesPerDay; ++minute) {
        const int base =
            ((minute - offset_minutes) % kMinutesPerDay + kMinutesPerDay) % kMinutesPerDay;
        const ScheduleActivity expected = plain.activity_at(base);
        REQUIRE(day[static_cast<std::size_t>(minute)] == expected);
        REQUIRE(plain.activity_at(minute, season) == expected);
        REQUIRE(plain.activity_at(minute, query) == expected);
      }
    }
  }
}

TEST_CASE("schedule: seasonal query matches from_shift seasonal program", "[schedule][season]") {
  constexpr Shift kShifts[] = {Shift::Day, Shift::Evening, Shift::Night};
  for (const Shift shift : kShifts) {
    for (const SeasonMask season : kSeasons) {
      const Schedule plain = Schedule::from_shift(shift, kNoSeason);
      const Schedule seasonal = Schedule::from_shift(shift, season);
      for (int minute = 0; minute < kMinutesPerDay; ++minute) {
        REQUIRE(plain.activity_at(minute, season) == seasonal.activity_at(minute));
      }
    }
  }
}

TEST_CASE("schedule: and hours normalize around the season shift", "[schedule][season]") {
  Schedule schedule;
  assign_shift(schedule, shift_profile(Shift::Day));

  // Лето сдвигает программу на час назад, но запросы по минутам и часам
  // остаются согласованными и нормализуются по модулю.
  REQUIRE(schedule.activity_at(7 * 60, kSummer) == kWork);
  REQUIRE(schedule.activity_at_hour(7, kSummer) == kWork);
  REQUIRE(schedule.activity_at_hour(7 + 24, kSummer) == kWork);
  REQUIRE(schedule.activity_at_hour(7 - 24, kSummer) == kWork);
  REQUIRE(schedule.activity_at(-23 * 60, kSummer) == schedule.activity_at((24 - 23) * 60, kSummer));
  REQUIRE(schedule.activity_at(1440 * 2 + 8 * 60, kWinter) ==
          schedule.activity_at(8 * 60, kWinter));
}

TEST_CASE("schedule: overlap policy picks priority or later slot", "[schedule][overlap]") {
  Schedule schedule;
  REQUIRE(schedule.set_block(0, ScheduleBlock{8, 17, kWork}));
  REQUIRE(schedule.set_block(1, ScheduleBlock{0, 24, kSleep}));

  // Прежнее правило: побеждает блок с большим индексом слота.
  REQUIRE(schedule.activity_at(9 * 60) == kSleep);
  ActivityQuery later;
  later.overlap = OverlapPolicy::LaterSlot;
  REQUIRE(schedule.activity_at(9 * 60, later) == kSleep);

  // Приоритет работы 1 против сна 4: работа перекрывает более поздний слот.
  const ActivityPriorities day = shift_profile(Shift::Day).priorities;
  ActivityQuery priority;
  priority.overlap = OverlapPolicy::HigherPriority;
  priority.priorities = &day;
  REQUIRE(schedule.activity_at(9 * 60, priority) == kWork);
  REQUIRE(schedule.activity_at(18 * 60, priority) == kSleep);

  // Обратный порядок приоритетов: сон важнее, хотя его слот раньше.
  ActivityPriorities sleep_first;
  sleep_first.set_priority(kSleep, 1);
  sleep_first.set_priority(kWork, 4);
  ActivityQuery reversed;
  reversed.overlap = OverlapPolicy::HigherPriority;
  reversed.priorities = &sleep_first;
  REQUIRE(schedule.activity_at(9 * 60, reversed) == kSleep);

  // Равные приоритеты и nullptr вырождаются в правило слота.
  const ActivityPriorities equal;
  ActivityQuery tied;
  tied.overlap = OverlapPolicy::HigherPriority;
  tied.priorities = &equal;
  REQUIRE(schedule.activity_at(9 * 60, tied) == kSleep);
  ActivityQuery no_table;
  no_table.overlap = OverlapPolicy::HigherPriority;
  REQUIRE(schedule.activity_at(9 * 60, no_table) == kSleep);
}

TEST_CASE("schedule: priority overlap works together with the season shift",
          "[schedule][overlap]") {
  Schedule schedule;
  REQUIRE(schedule.set_block(0, ScheduleBlock{8, 17, kWork}));
  REQUIRE(schedule.set_block(1, ScheduleBlock{0, 24, kSleep}));

  const ActivityPriorities day = shift_profile(Shift::Day).priorities;
  ActivityQuery query;
  query.season = kSummer;
  query.overlap = OverlapPolicy::HigherPriority;
  query.priorities = &day;

  // Летом работа занимает 7..16, поэтому 9:00 — ещё работа, а 16:00 — уже сон.
  REQUIRE(schedule.activity_at(9 * 60, query) == kWork);
  REQUIRE(schedule.activity_at(16 * 60, query) == kSleep);
  REQUIRE(schedule.activity_at(6 * 60 + 59, query) == kSleep);
}

TEST_CASE("schedule: fill_day with a query matches per-minute activity", "[schedule][query]") {
  Schedule schedule;
  assign_shift(schedule, shift_profile(Shift::Night));
  const ActivityPriorities night = shift_profile(Shift::Night).priorities;

  for (const SeasonMask season : {kNoSeason, kSummer, kWinter}) {
    ActivityQuery query;
    query.season = season;
    query.overlap = OverlapPolicy::HigherPriority;
    query.priorities = &night;

    std::array<ScheduleActivity, kMinutesPerDay> day{};
    schedule.fill_day(day.data(), query);
    for (int minute = 0; minute < kMinutesPerDay; ++minute) {
      REQUIRE(day[static_cast<std::size_t>(minute)] == schedule.activity_at(minute, query));
    }
  }

  // Пустое расписание остаётся Idle при любом запросе.
  const Schedule empty;
  std::array<ScheduleActivity, kMinutesPerDay> day{};
  ActivityQuery query;
  query.season = kWinter;
  empty.fill_day(day.data(), query);
  for (const ScheduleActivity activity : day) {
    REQUIRE(activity == ScheduleActivity::Idle);
  }
}

TEST_CASE("schedule: fill_day priority cache matches activity_at on overlapping blocks",
          "[schedule][query][overlap]") {
  Schedule schedule;
  REQUIRE(schedule.set_block(0, ScheduleBlock{8, 17, kWork}));
  REQUIRE(schedule.set_block(1, ScheduleBlock{0, 24, kSleep}));
  REQUIRE(schedule.set_block(2, ScheduleBlock{9, 10, kEat}));
  const ActivityPriorities day = shift_profile(Shift::Day).priorities;

  for (const SeasonMask season : {kNoSeason, kSummer, kWinter}) {
    ActivityQuery query;
    query.season = season;
    query.overlap = OverlapPolicy::HigherPriority;
    query.priorities = &day;

    std::array<ScheduleActivity, kMinutesPerDay> day_table{};
    schedule.fill_day(day_table.data(), query);
    for (int minute = 0; minute < kMinutesPerDay; ++minute) {
      REQUIRE(day_table[static_cast<std::size_t>(minute)] == schedule.activity_at(minute, query));
    }
  }

  // Мутация блоков сбрасывает кэш 24-часового победителя по приоритетам.
  REQUIRE(schedule.remove_block(0));
  ActivityQuery query;
  query.overlap = OverlapPolicy::HigherPriority;
  query.priorities = &day;
  std::array<ScheduleActivity, kMinutesPerDay> day_table{};
  schedule.fill_day(day_table.data(), query);
  // Работы больше нет: в 9:00 работа (1) уступила еде (2), а сон (4) — уже еде.
  REQUIRE(day_table[9 * 60] == kEat);
  REQUIRE(schedule.activity_at(9 * 60, query) == kEat);
  REQUIRE(day_table[18 * 60] == kSleep);
}

TEST_CASE("schedule: assign_shift clears the previous program and closes degenerate windows",
          "[schedule][assign]") {
  Schedule schedule = Schedule::standard_day();
  assign_shift(schedule, shift_profile(Shift::Night));
  REQUIRE(schedule.count() == 5);
  for (std::size_t slot = schedule.count(); slot < Schedule::kCapacity; ++slot) {
    REQUIRE_FALSE(schedule.has_block(slot));
  }

  // Работа на все сутки: один блок, никаких дыр от вытесненных сном/едой часов.
  ShiftProfile full_day;
  full_day.work_start_hour = 0;
  full_day.work_end_hour = 24;
  Schedule all_work;
  assign_shift(all_work, full_day);
  REQUIRE(all_work.count() == 1);
  REQUIRE(all_work.covered_minutes() == kMinutesPerDay);
  REQUIRE(all_work.validate() == ScheduleIssue::None);
  REQUIRE(all_work.activity_at(0) == kWork);
  REQUIRE(all_work.activity_at(23 * 60 + 59) == kWork);

  // Короткая смена 10..12: сон/еда/отдых всё равно покрывают остаток суток.
  ShiftProfile short_shift = shift_profile(Shift::Day);
  short_shift.work_start_hour = 10;
  short_shift.work_end_hour = 12;
  Schedule short_day;
  assign_shift(short_day, short_shift);
  REQUIRE(short_day.covered_minutes() == kMinutesPerDay);
  REQUIRE(short_day.validate() == ScheduleIssue::None);
  REQUIRE(short_day.activity_at(10 * 60) == kWork);
  REQUIRE(short_day.activity_at(11 * 60 + 59) == kWork);
  REQUIRE(short_day.activity_at(9 * 60) == kEat);
  REQUIRE(short_day.activity_at(12 * 60) == kEat);
  REQUIRE(short_day.activity_at(3 * 60) == kSleep);
  REQUIRE(short_day.activity_at(20 * 60) == kLeisure);
}
