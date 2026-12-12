#include "time.hpp"

#include <cstdio>

namespace nd {

void advance(Clock& clock, Tick ticks) noexcept {
  if (ticks == 0) {
    return;
  }

  // Тики внутри дня: перенос в дни одним делением, без цикла по тикам.
  const std::uint64_t ticks_in_day =
      static_cast<std::uint64_t>(clock.tick_in_day) + static_cast<std::uint64_t>(ticks);
  const std::uint64_t days = ticks_in_day / ticks_per_day;
  clock.tick_in_day = static_cast<std::uint32_t>(ticks_in_day % ticks_per_day);
  clock.tick += ticks;

  // Дни считаем от 1 января текущего года; год всегда 336 дней.
  const std::uint64_t total_days = static_cast<std::uint64_t>(clock.day - 1u) +
                                   static_cast<std::uint64_t>(clock.month - 1u) * days_per_month +
                                   days;
  const std::uint64_t years = total_days / days_per_year;
  const std::uint64_t day_in_year = total_days % days_per_year;

  clock.year += static_cast<std::uint32_t>(years);
  clock.month = static_cast<std::uint32_t>(day_in_year / days_per_month) + 1u;
  clock.day = static_cast<std::uint32_t>(day_in_year % days_per_month) + 1u;
}

std::uint32_t day_of_year(const Clock& clock) noexcept {
  return (clock.month - 1u) * days_per_month + clock.day;
}

std::string date_string(const Clock& clock) {
  char buffer[64];
  std::snprintf(buffer, sizeof(buffer), "%04u-%02u-%02u", static_cast<unsigned>(clock.year),
                static_cast<unsigned>(clock.month), static_cast<unsigned>(clock.day));
  return std::string(buffer);
}

} // namespace nd
