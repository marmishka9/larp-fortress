#pragma once

// ---------------------------------------------------------------------------
// src/core/time/time.hpp — тик, календарь и скорости симуляции (M1-TIME-01).
//
// Зона: src/core/time/** (AGENTS.md §2). Clock — POD из
// include/contracts/core.hpp; модуль не добавляет ему полей и не хранит
// глобального состояния. Все функции принимают часы или состояние по ссылке.
//
// Календарь (docs/SPEC.md §3):
//   * 1 день = 1200 тиков при 20 Гц (60 с на x1);
//   * 28 дней в месяце, 12 месяцев в году;
//   * 336 дней в году, високосных лет нет;
//   * tick_in_day 0..1199, day 1..28, month 1..12, year >= 1.
//
// day_of_year() — номер дня в году, 1..336 (1 января == 1).
// date_string() — "YYYY-MM-DD" (год минимум из 4 цифр, без локали).
//
// Скорости: у Clock в контракте нет поля скорости (она живёт в
// SystemContext::speed), поэтому set_speed() меняет переданное значение, а
// target_ticks_per_second() переводит множитель в целевую частоту тиков.
// 0 — пауза; 1/2/4/8 -> 20/40/80/160 тиков/с. Неизвестный множитель
// отклоняется set_speed() и даёт 0 в target_ticks_per_second().
// ---------------------------------------------------------------------------

#include <cstdint>
#include <string>

#include "contracts/core.hpp"

namespace nd {

inline constexpr std::uint32_t ticks_per_day = 1200;
inline constexpr std::uint32_t days_per_month = 28;
inline constexpr std::uint32_t months_per_year = 12;
inline constexpr std::uint32_t days_per_year = days_per_month * months_per_year; // 336
inline constexpr Tick ticks_per_year = static_cast<Tick>(ticks_per_day) * days_per_year;

// Сдвигает часы на ticks вперёд. Не теряет тики и корректно переносит
// tick_in_day -> day -> month -> year. Часы должны удовлетворять инвариантам
// из комментария выше; ticks == 0 не меняет состояние.
void advance(Clock& clock, Tick ticks) noexcept;

// День года: 1 января == 1, 28 декабря == 336.
std::uint32_t day_of_year(const Clock& clock) noexcept;

// "YYYY-MM-DD", например "0001-01-01". Год не обрезается: 10000 -> "10000".
std::string date_string(const Clock& clock);

// Пауза и множители x1/x2/x4/x8. Другие значения невалидны.
constexpr bool is_valid_speed(std::uint32_t multiplier) noexcept {
  return multiplier == 0 || multiplier == 1 || multiplier == 2 || multiplier == 4 ||
         multiplier == 8;
}

// Целевая частота тиков: 0 -> 0 (пауза), 1/2/4/8 -> 20/40/80/160, иначе 0.
constexpr std::uint32_t target_ticks_per_second(std::uint32_t multiplier) noexcept {
  switch (multiplier) {
  case 1:
    return kBaseTickHz;
  case 2:
    return kBaseTickHz * 2u;
  case 4:
    return kBaseTickHz * 4u;
  case 8:
    return kBaseTickHz * 8u;
  default:
    return 0;
  }
}

// Меняет множитель скорости. Невалидное значение отклоняется, state не
// меняется. Возвращает true, если значение принято.
constexpr bool set_speed(std::uint32_t& multiplier, std::uint32_t value) noexcept {
  if (!is_valid_speed(value)) {
    return false;
  }
  multiplier = value;
  return true;
}

} // namespace nd
