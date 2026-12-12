// src/sim/needs/needs.cpp — потребности жителя (M5-NEEDS-01).
//
// Зона: src/sim/needs/** (AGENTS.md §2). Контракт: include/contracts/sim.hpp.
//
// Формулы:
//   логическое значение 0..100 <-> байт 0..255:
//     storage = round(logical / 100 * 255)
//     logical = storage * (100 / 255)
//   падение за вызов:
//     logical -= NeedRate::per_game_hour * game_hours
//   после вычитания значение зажимается в 0..100 (и, значит, байт в 0..255).
//
// Игровые сутки — 24 игровых часа (docs/SPEC.md §6.1): 1200 тиков по 20 Гц,
// 60 реальных секунд на ×1. game_hours_from_real_seconds переводит секунды в
// игровые часы, чтобы вызывающий не дублировал константы.

#include "needs.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace nd {

// Горячий путь идёт по байтам Needs напрямую. Контракт гарантирует порядок
// полей (sim.hpp: «Field order MUST match NeedKind») и размер 8, поэтому
// смещения фиксированы; переставленный порядок сломает сборку, а не логику.
static_assert(offsetof(Needs, hunger) == 0, "Needs::hunger must be NeedKind 0");
static_assert(offsetof(Needs, thirst) == 1, "Needs::thirst must be NeedKind 1");
static_assert(offsetof(Needs, sleep) == 2, "Needs::sleep must be NeedKind 2");
static_assert(offsetof(Needs, comfort) == 3, "Needs::comfort must be NeedKind 3");
static_assert(offsetof(Needs, hygiene) == 4, "Needs::hygiene must be NeedKind 4");
static_assert(offsetof(Needs, social) == 5, "Needs::social must be NeedKind 5");
static_assert(offsetof(Needs, fun) == 6, "Needs::fun must be NeedKind 6");
static_assert(offsetof(Needs, safety) == 7, "Needs::safety must be NeedKind 7");

namespace {

constexpr float kStoragePerPoint = kNeedStorageMax / kNeedMax; // 2.55
constexpr float kPointPerStorage = kNeedMax / kNeedStorageMax; // ~0.392
constexpr float kGameHoursPerRealSecond = kGameHoursPerDay / kGameDayRealSeconds;

std::uint8_t* need_bytes(Needs& needs) noexcept {
  return reinterpret_cast<std::uint8_t*>(&needs);
}

const std::uint8_t* need_bytes(const Needs& needs) noexcept {
  return reinterpret_cast<const std::uint8_t*>(&needs);
}

int round_storage(float value) noexcept {
  // Ожидается value >= 0; защита от отрицательного и переполнения — на месте.
  if (!(value > 0.0f)) {
    return 0;
  }
  const int rounded = static_cast<int>(value + 0.5f);
  return rounded > 255 ? 255 : rounded;
}

std::uint8_t need_byte(const Needs& needs, NeedKind kind) noexcept {
  switch (kind) {
  case NeedKind::Hunger:
    return needs.hunger;
  case NeedKind::Thirst:
    return needs.thirst;
  case NeedKind::Sleep:
    return needs.sleep;
  case NeedKind::Comfort:
    return needs.comfort;
  case NeedKind::Hygiene:
    return needs.hygiene;
  case NeedKind::Social:
    return needs.social;
  case NeedKind::Fun:
    return needs.fun;
  case NeedKind::Safety:
    return needs.safety;
  case NeedKind::Count:
    break;
  }
  return 0;
}

void set_need_byte(Needs& needs, NeedKind kind, std::uint8_t value) noexcept {
  switch (kind) {
  case NeedKind::Hunger:
    needs.hunger = value;
    return;
  case NeedKind::Thirst:
    needs.thirst = value;
    return;
  case NeedKind::Sleep:
    needs.sleep = value;
    return;
  case NeedKind::Comfort:
    needs.comfort = value;
    return;
  case NeedKind::Hygiene:
    needs.hygiene = value;
    return;
  case NeedKind::Social:
    needs.social = value;
    return;
  case NeedKind::Fun:
    needs.fun = value;
    return;
  case NeedKind::Safety:
    needs.safety = value;
    return;
  case NeedKind::Count:
    return;
  }
}

float clamp_need(float value) noexcept {
  if (!std::isfinite(value)) {
    return kNeedMin;
  }
  if (value < kNeedMin) {
    return kNeedMin;
  }
  if (value > kNeedMax) {
    return kNeedMax;
  }
  return value;
}

} // namespace

float need_value(const Needs& needs, NeedKind kind) noexcept {
  return static_cast<float>(need_byte(needs, kind)) * kPointPerStorage;
}

void set_need_value(Needs& needs, NeedKind kind, float value) noexcept {
  const float clamped = clamp_need(value);
  set_need_byte(needs, kind, static_cast<std::uint8_t>(round_storage(clamped * kStoragePerPoint)));
}

NeedArray need_values(const Needs& needs) noexcept {
  NeedArray values{};
  const std::uint8_t* bytes = need_bytes(needs);
  for (std::size_t i = 0; i < kNeedCount; ++i) {
    values[i] = static_cast<float>(bytes[i]) * kPointPerStorage;
  }
  return values;
}

void set_need_values(Needs& needs, const NeedArray& values) noexcept {
  for (std::size_t i = 0; i < kNeedCount; ++i) {
    set_need_value(needs, static_cast<NeedKind>(i), values[i]);
  }
}

NeedRates NeedRates::defaults() noexcept {
  // docs/SPEC.md §6.1: падение за игровой день / 24 часа.
  NeedRates rates;
  rates.set_rate(NeedKind::Hunger, 25.0f / kGameHoursPerDay);
  rates.set_rate(NeedKind::Thirst, 40.0f / kGameHoursPerDay);
  rates.set_rate(NeedKind::Sleep, 30.0f / kGameHoursPerDay);
  rates.set_rate(NeedKind::Comfort, 0.0f); // зависит от среды
  rates.set_rate(NeedKind::Hygiene, 20.0f / kGameHoursPerDay);
  rates.set_rate(NeedKind::Social, 30.0f / kGameHoursPerDay);
  rates.set_rate(NeedKind::Fun, 25.0f / kGameHoursPerDay);
  rates.set_rate(NeedKind::Safety, 0.0f); // от событий
  return rates;
}

NeedRates NeedRates::from_creature(const CreatureDef& def) noexcept {
  NeedRates rates = defaults();
  for (const NeedRate& need_rate : def.need_rates) {
    if (need_rate.need == NeedKind::Count) {
      continue;
    }
    rates.set_rate(need_rate.need, need_rate.per_game_hour);
  }
  return rates;
}

float NeedRates::rate(NeedKind kind) const noexcept {
  const std::size_t index = static_cast<std::size_t>(kind);
  return index < per_game_hour.size() ? per_game_hour[index] : 0.0f;
}

void NeedRates::set_rate(NeedKind kind, float value) noexcept {
  const std::size_t index = static_cast<std::size_t>(kind);
  if (index >= per_game_hour.size()) {
    return;
  }
  per_game_hour[index] = value > 0.0f && std::isfinite(value) ? value : 0.0f;
}

float game_hours_from_real_seconds(float seconds) noexcept {
  if (!(seconds > 0.0f) || !std::isfinite(seconds)) {
    return 0.0f;
  }
  return seconds * kGameHoursPerRealSecond;
}

NeedFlags need_flags(const Needs& needs, const NeedThresholds& thresholds) noexcept {
  NeedFlags flags;
  flags.hungry = need_value(needs, NeedKind::Hunger) < thresholds.hunger;
  flags.thirsty = need_value(needs, NeedKind::Thirst) < thresholds.thirst;
  flags.tired = need_value(needs, NeedKind::Sleep) < thresholds.sleep;
  return flags;
}

void tick_needs(Needs& needs, const NeedRates& rates, float game_hours) noexcept {
  if (!(game_hours > 0.0f) || !std::isfinite(game_hours)) {
    return;
  }
  std::uint8_t* bytes = need_bytes(needs);
  const float* per_hour = rates.per_game_hour.data();
  for (std::size_t i = 0; i < kNeedCount; ++i) {
    // Перевод падения 0..100 за час в единицы хранения 0..255.
    const float drop = per_hour[i] * game_hours * kStoragePerPoint;
    if (!(drop > 0.0f)) {
      continue;
    }
    const float value = static_cast<float>(bytes[i]) - drop;
    bytes[i] = static_cast<std::uint8_t>(value <= 0.0f ? 0 : round_storage(value));
  }
}

} // namespace nd
