// tests/core/time/test_time.cpp — тесты зоны core/time (M1-TIME-01).
//
// Зона: tests/core/time/** (AGENTS.md §2).
//
// Проверяем контракт календаря и скоростей:
//   * 1200 тиков = день, 28 дней = месяц, 12 месяцев = год;
//   * перенос через границы дня/месяца/года, високосных лет нет (336 дней);
//   * date_string на границах и day_of_year 1..336;
//   * advance 10 лет без потерь и тот же результат по частям;
//   * скорости 0/1/2/4/8 -> 0/20/40/80/160 тиков/с;
//   * нет глобального состояния: два Clock/скорости независимы.

#include <cstdint>
#include <string>

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

#include "time.hpp"

static_assert(nd::ticks_per_day == 1200, "1 день = 1200 тиков");
static_assert(nd::days_per_month == 28, "28 дней в месяце");
static_assert(nd::months_per_year == 12, "12 месяцев в году");
static_assert(nd::days_per_year == 336, "336 дней в году, високосов нет");
static_assert(nd::ticks_per_year == 403200, "1 год = 336 * 1200 тиков");
static_assert(nd::kBaseTickHz * 60u == nd::ticks_per_day, "день = 60 секунд на x1");
static_assert(nd::target_ticks_per_second(1) == 20, "x1 -> 20 тиков/с");
static_assert(nd::target_ticks_per_second(2) == 40, "x2 -> 40 тиков/с");
static_assert(nd::target_ticks_per_second(4) == 80, "x4 -> 80 тиков/с");
static_assert(nd::target_ticks_per_second(8) == 160, "x8 -> 160 тиков/с");

namespace {

constexpr nd::Tick kTenYears = nd::ticks_per_year * 10;
constexpr nd::Tick kOneMonth = nd::ticks_per_year / nd::months_per_year;

} // namespace

TEST_CASE("core_time: 1200 ticks make one day", "[core][time]") {
  nd::Clock clock{};
  REQUIRE(clock.tick == 0);
  REQUIRE(clock.tick_in_day == 0);
  REQUIRE(clock.day == 1);
  REQUIRE(clock.month == 1);
  REQUIRE(clock.year == 1);

  nd::advance(clock, static_cast<nd::Tick>(nd::ticks_per_day) - 1u);
  REQUIRE(clock.tick == 1199);
  REQUIRE(clock.tick_in_day == 1199);
  REQUIRE(clock.day == 1);
  REQUIRE(clock.month == 1);
  REQUIRE(clock.year == 1);

  nd::advance(clock, 1);
  REQUIRE(clock.tick == 1200);
  REQUIRE(clock.tick_in_day == 0);
  REQUIRE(clock.day == 2);
  REQUIRE(clock.month == 1);
  REQUIRE(clock.year == 1);
}

TEST_CASE("core_time: 28 days make a month and 12 months make a year", "[core][time]") {
  nd::Clock month_clock{};
  nd::advance(month_clock, static_cast<nd::Tick>(nd::ticks_per_day) * nd::days_per_month);
  REQUIRE(month_clock.tick == 33600);
  REQUIRE(month_clock.tick_in_day == 0);
  REQUIRE(month_clock.day == 1);
  REQUIRE(month_clock.month == 2);
  REQUIRE(month_clock.year == 1);

  nd::Clock year_clock{};
  nd::advance(year_clock, nd::ticks_per_year);
  REQUIRE(year_clock.tick == nd::ticks_per_year);
  REQUIRE(year_clock.tick_in_day == 0);
  REQUIRE(year_clock.day == 1);
  REQUIRE(year_clock.month == 1);
  REQUIRE(year_clock.year == 2);
}

TEST_CASE("core_time: calendar carries over month and year boundaries", "[core][time]") {
  // Последний тик января -> 1 февраля.
  nd::Clock month{};
  nd::advance(month, static_cast<nd::Tick>(nd::ticks_per_day) * nd::days_per_month - 1u);
  REQUIRE(month.tick_in_day == 1199);
  REQUIRE(month.day == 28);
  REQUIRE(month.month == 1);
  REQUIRE(nd::date_string(month) == "0001-01-28");

  nd::advance(month, 1);
  REQUIRE(month.tick_in_day == 0);
  REQUIRE(month.day == 1);
  REQUIRE(month.month == 2);
  REQUIRE(month.year == 1);
  REQUIRE(nd::date_string(month) == "0001-02-01");

  // Последний тик года -> 1 января следующего года (високоса нет).
  nd::Clock year{};
  nd::advance(year, nd::ticks_per_year - 1u);
  REQUIRE(year.tick_in_day == 1199);
  REQUIRE(year.day == 28);
  REQUIRE(year.month == 12);
  REQUIRE(year.year == 1);
  REQUIRE(nd::day_of_year(year) == 336);
  REQUIRE(nd::date_string(year) == "0001-12-28");

  nd::advance(year, 1);
  REQUIRE(year.tick_in_day == 0);
  REQUIRE(year.day == 1);
  REQUIRE(year.month == 1);
  REQUIRE(year.year == 2);
  REQUIRE(nd::day_of_year(year) == 1);
  REQUIRE(nd::date_string(year) == "0002-01-01");
}

TEST_CASE("core_time: day_of_year covers the whole 336-day year", "[core][time]") {
  nd::Clock clock{};
  REQUIRE(nd::day_of_year(clock) == 1);

  clock.day = 28;
  REQUIRE(nd::day_of_year(clock) == 28);

  clock.month = 2;
  clock.day = 1;
  REQUIRE(nd::day_of_year(clock) == 29);

  clock.month = 12;
  clock.day = 28;
  REQUIRE(nd::day_of_year(clock) == 336);

  nd::Clock next_year{};
  nd::advance(next_year, nd::ticks_per_year);
  REQUIRE(nd::day_of_year(next_year) == 1);
}

TEST_CASE("core_time: date_string is stable on calendar boundaries", "[core][time]") {
  nd::Clock clock{};
  REQUIRE(nd::date_string(clock) == "0001-01-01");

  clock.year = 42;
  clock.month = 7;
  clock.day = 9;
  REQUIRE(nd::date_string(clock) == "0042-07-09");

  clock.year = 9999;
  clock.month = 12;
  clock.day = 28;
  REQUIRE(nd::date_string(clock) == "9999-12-28");

  // Год не обрезается до четырёх цифр.
  clock.year = 10000;
  clock.month = 1;
  clock.day = 1;
  REQUIRE(nd::date_string(clock) == "10000-01-01");
}

TEST_CASE("core_time: ten years advance without losing ticks", "[core][time]") {
  nd::Clock clock{};
  nd::advance(clock, kTenYears);

  REQUIRE(clock.tick == kTenYears);
  REQUIRE(clock.tick_in_day == 0);
  REQUIRE(clock.day == 1);
  REQUIRE(clock.month == 1);
  REQUIRE(clock.year == 11);
  REQUIRE(nd::date_string(clock) == "0011-01-01");

  // Тот же результат при движении по месяцу: тики не теряются.
  nd::Clock chunked{};
  for (std::uint32_t month = 0; month < nd::months_per_year * 10u; ++month) {
    nd::advance(chunked, kOneMonth);
  }
  REQUIRE(chunked.tick == clock.tick);
  REQUIRE(chunked.tick_in_day == clock.tick_in_day);
  REQUIRE(chunked.day == clock.day);
  REQUIRE(chunked.month == clock.month);
  REQUIRE(chunked.year == clock.year);
}

TEST_CASE("core_time: advance by zero changes nothing", "[core][time]") {
  nd::Clock clock{};
  clock.tick = 123456;
  clock.tick_in_day = 456;
  clock.day = 17;
  clock.month = 6;
  clock.year = 3;

  const nd::Clock before = clock;
  nd::advance(clock, 0);

  REQUIRE(clock.tick == before.tick);
  REQUIRE(clock.tick_in_day == before.tick_in_day);
  REQUIRE(clock.day == before.day);
  REQUIRE(clock.month == before.month);
  REQUIRE(clock.year == before.year);
}

TEST_CASE("core_time: speed multipliers map to target ticks per second", "[core][time]") {
  REQUIRE(nd::target_ticks_per_second(0) == 0);
  REQUIRE(nd::target_ticks_per_second(1) == 20);
  REQUIRE(nd::target_ticks_per_second(2) == 40);
  REQUIRE(nd::target_ticks_per_second(4) == 80);
  REQUIRE(nd::target_ticks_per_second(8) == 160);

  REQUIRE(nd::is_valid_speed(0));
  REQUIRE(nd::is_valid_speed(1));
  REQUIRE(nd::is_valid_speed(2));
  REQUIRE(nd::is_valid_speed(4));
  REQUIRE(nd::is_valid_speed(8));

  REQUIRE_FALSE(nd::is_valid_speed(3));
  REQUIRE_FALSE(nd::is_valid_speed(16));
  REQUIRE(nd::target_ticks_per_second(3) == 0);
}

TEST_CASE("core_time: set_speed accepts only pause and 1/2/4/8", "[core][time]") {
  std::uint32_t speed = 1;
  REQUIRE(nd::set_speed(speed, 8));
  REQUIRE(speed == 8);
  REQUIRE(nd::target_ticks_per_second(speed) == 160);

  // Невалидное значение не портит текущее состояние.
  REQUIRE_FALSE(nd::set_speed(speed, 3));
  REQUIRE(speed == 8);

  REQUIRE(nd::set_speed(speed, 0));
  REQUIRE(speed == 0);
  REQUIRE(nd::target_ticks_per_second(speed) == 0);

  REQUIRE(nd::set_speed(speed, 1));
  REQUIRE(speed == 1);
}

TEST_CASE("core_time: clocks and speeds do not share state", "[core][time]") {
  nd::Clock first{};
  nd::Clock second{};

  nd::advance(first, nd::ticks_per_year);
  REQUIRE(first.year == 2);
  REQUIRE(second.tick == 0);
  REQUIRE(second.tick_in_day == 0);
  REQUIRE(second.day == 1);
  REQUIRE(second.month == 1);
  REQUIRE(second.year == 1);

  std::uint32_t first_speed = 1;
  std::uint32_t second_speed = 8;
  REQUIRE(nd::set_speed(first_speed, 4));
  REQUIRE(first_speed == 4);
  REQUIRE(second_speed == 8);
}
