// src/sim/culture/culture.cpp — реализация M31-CULTURE-01.
//
// Зона: src/sim/culture/**, тесты — tests/sim/culture/**. Контракты не
// меняются. Модель, веса видов, детерминизм и бюджет — в culture.hpp.
//
// Суммы по активным местам кешируются, поэтому daily_bonus — O(1) и не
// аллоцирует. maybe_festival тоже без аллокаций: один бросок Rng только в день,
// когда праздник действительно проводится.

#include "culture.hpp"

#include <cstddef>
#include <cstdint>

namespace nd {
namespace {

// Качество всегда 0..1; NaN и отрицательные значения -> 0.
float clamp_quality(float quality01) noexcept {
  if (!(quality01 > 0.0f)) {
    return 0.0f;
  }
  return quality01 > 1.0f ? 1.0f : quality01;
}

// Неотрицательная величина; NaN -> 0, +inf остаётся (потолок применит лимит).
float clamp_non_negative(float value) noexcept {
  return value > 0.0f ? value : 0.0f;
}

CultureTuning sanitize(CultureTuning tuning) noexcept {
  tuning.mood_bonus_per_quality = clamp_non_negative(tuning.mood_bonus_per_quality);
  tuning.social_bonus = clamp_non_negative(tuning.social_bonus);
  tuning.max_mood_bonus = clamp_non_negative(tuning.max_mood_bonus);
  tuning.festival_bonus = clamp_non_negative(tuning.festival_bonus);
  if (tuning.festival_cooldown_days == 0) {
    tuning.festival_cooldown_days = 1;
  }
  return tuning;
}

bool valid_kind(VenueKind kind) noexcept {
  return static_cast<std::uint8_t>(kind) < static_cast<std::uint8_t>(VenueKind::Count);
}

float mood_weight(VenueKind kind) noexcept {
  switch (kind) {
  case VenueKind::Shrine:
    return 1.0f;
  case VenueKind::Tavern:
    return 0.25f;
  case VenueKind::Art:
    return 0.75f;
  case VenueKind::Count:
    break;
  }
  return 0.0f;
}

float social_weight(VenueKind kind) noexcept {
  switch (kind) {
  case VenueKind::Shrine:
    return 0.25f;
  case VenueKind::Tavern:
    return 1.0f;
  case VenueKind::Art:
    return 0.5f;
  case VenueKind::Count:
    break;
  }
  return 0.0f;
}

// Редкость вида для art_value: храм — редкая и ценная постройка, искусство —
// эталон, таверна — повседневность.
float rarity_weight(VenueKind kind) noexcept {
  switch (kind) {
  case VenueKind::Shrine:
    return 1.5f;
  case VenueKind::Art:
    return 1.0f;
  case VenueKind::Tavern:
    return 0.5f;
  case VenueKind::Count:
    break;
  }
  return 0.0f;
}

float cap_bonus(float value, float max_bonus) noexcept {
  if (!(value > 0.0f)) {
    return 0.0f;
  }
  return value > max_bonus ? max_bonus : value;
}

} // namespace

CultureSystem::CultureSystem(CultureTuning tuning) noexcept : tuning_(sanitize(tuning)) {}

void CultureSystem::set_tuning(CultureTuning tuning) noexcept {
  tuning_ = sanitize(tuning);
}

// --- регистрация ----------------------------------------------------------

VenueId CultureSystem::add_venue(VenueKind kind, float quality01, Vec3i pos, float upkeep) {
  if (!valid_kind(kind) || next_id_ == kNoVenue) {
    return kNoVenue;
  }

  Venue venue;
  venue.id = next_id_;
  venue.kind = kind;
  venue.pos = pos;
  venue.quality01 = clamp_quality(quality01);
  venue.upkeep = clamp_non_negative(upkeep);
  venue.active = true;

  venues_.push_back(venue);
  ++next_id_;
  apply_active_contribution(venues_.back(), true);
  return venue.id;
}

VenueId CultureSystem::add_venue(VenueKind kind, float quality01, Vec3i pos, float upkeep,
                                 std::uint32_t capacity) {
  const VenueId id = add_venue(kind, quality01, pos, upkeep);
  if (id == kNoVenue) {
    return kNoVenue;
  }
  Venue* venue = find_venue(id);
  if (venue != nullptr) {
    venue->capacity = capacity;
  }
  return id;
}

bool CultureSystem::remove_venue(VenueId id) noexcept {
  for (std::size_t i = 0; i < venues_.size(); ++i) {
    if (venues_[i].id != id) {
      continue;
    }
    if (venues_[i].active) {
      apply_active_contribution(venues_[i], false);
    }
    venues_.erase(venues_.begin() + static_cast<std::ptrdiff_t>(i));
    return true;
  }
  return false;
}

bool CultureSystem::set_active(VenueId id, bool active) noexcept {
  Venue* venue = find_venue(id);
  if (venue == nullptr) {
    return false;
  }
  if (venue->active == active) {
    return true;
  }
  apply_active_contribution(*venue, active);
  venue->active = active;
  return true;
}

bool CultureSystem::set_quality(VenueId id, float quality01) noexcept {
  Venue* venue = find_venue(id);
  if (venue == nullptr) {
    return false;
  }
  const float next = clamp_quality(quality01);
  if (venue->active) {
    const float delta = next - venue->quality01;
    mood_quality_sum_ += delta * mood_weight(venue->kind);
    social_quality_sum_ += delta * social_weight(venue->kind);
  }
  venue->quality01 = next;
  return true;
}

bool CultureSystem::set_capacity(VenueId id, std::uint32_t capacity) noexcept {
  Venue* venue = find_venue(id);
  if (venue == nullptr) {
    return false;
  }
  venue->capacity = capacity;
  return true;
}

// --- чтение ---------------------------------------------------------------

const Venue* CultureSystem::venue(VenueId id) const noexcept {
  return find_venue(id);
}

const Venue* CultureSystem::find_venue(VenueId id) const noexcept {
  if (id == kNoVenue) {
    return nullptr;
  }
  for (const Venue& venue : venues_) {
    if (venue.id == id) {
      return &venue;
    }
  }
  return nullptr;
}

Venue* CultureSystem::find_venue(VenueId id) noexcept {
  if (id == kNoVenue) {
    return nullptr;
  }
  for (Venue& venue : venues_) {
    if (venue.id == id) {
      return &venue;
    }
  }
  return nullptr;
}

// --- ежедневный вклад -----------------------------------------------------

CultureBonus CultureSystem::daily_bonus(std::uint32_t pop) const noexcept {
  CultureBonus bonus;
  if (pop == 0 || active_count_ == 0) {
    return bonus;
  }
  bonus.mood_delta =
      cap_bonus(tuning_.mood_bonus_per_quality * mood_quality_sum_, tuning_.max_mood_bonus);
  bonus.social_delta =
      cap_bonus(tuning_.social_bonus * social_quality_sum_, tuning_.max_mood_bonus);
  return bonus;
}

// --- праздники ------------------------------------------------------------

bool CultureSystem::maybe_festival(std::uint32_t day, std::uint32_t pop, Rng& rng) noexcept {
  // Порог населения проверяется первым: отклонённый вызов не трогает ни
  // состояние, ни Rng.
  if (pop < tuning_.festival_min_pop) {
    return false;
  }

  if (festival_held_) {
    // День идёт назад (перезагрузка часов) — праздник не проводится.
    if (day < last_festival_day_) {
      return false;
    }
    if (day - last_festival_day_ < tuning_.festival_cooldown_days) {
      return false;
    }
  } else if (day < tuning_.festival_cooldown_days) {
    // Первый праздник — не раньше, чем через cooldown от начала игры.
    return false;
  }

  // Разовый бонус: ±25% вокруг festival_bonus. Один бросок на праздник, поэтому
  // одинаковый сид и одинаковый порядок вызовов дают одинаковый результат.
  const float roll = rng.next_float();
  last_festival_bonus_ = tuning_.festival_bonus * (0.75f + 0.5f * roll);
  last_festival_day_ = day;
  festival_held_ = true;
  if (festival_count_ != 0xFFFFFFFFu) {
    ++festival_count_;
  }
  return true;
}

// --- ценность -------------------------------------------------------------

float CultureSystem::art_value(VenueId id) const noexcept {
  const Venue* venue = find_venue(id);
  if (venue == nullptr || !venue->active) {
    return 0.0f;
  }
  return venue->quality01 * rarity_weight(venue->kind);
}

// --- служебное ------------------------------------------------------------

void CultureSystem::apply_active_contribution(const Venue& venue, bool add) noexcept {
  const float delta = add ? venue.quality01 : -venue.quality01;
  mood_quality_sum_ += delta * mood_weight(venue.kind);
  social_quality_sum_ += delta * social_weight(venue.kind);
  active_upkeep_ += add ? venue.upkeep : -venue.upkeep;
  if (add) {
    ++active_count_;
  } else if (active_count_ > 0) {
    --active_count_;
  }
}

std::size_t CultureSystem::memory_bytes() const noexcept {
  return venues_.capacity() * sizeof(Venue);
}

void CultureSystem::clear() noexcept {
  venues_.clear();
  next_id_ = 0;
  mood_quality_sum_ = 0.0f;
  social_quality_sum_ = 0.0f;
  active_count_ = 0;
  last_festival_day_ = 0;
  festival_count_ = 0;
  last_festival_bonus_ = 0.0f;
  festival_held_ = false;
  active_upkeep_ = 0.0f;
}

// --- содержание и посещаемость --------------------------------------------

float daily_upkeep(const CultureSystem& culture) noexcept {
  return culture.active_upkeep();
}

float attendance_bonus(const CultureSystem& culture, VenueId id, std::uint32_t visitors) noexcept {
  if (visitors == 0) {
    return 0.0f;
  }
  const Venue* venue = culture.venue(id);
  if (venue == nullptr || !venue->active || venue->capacity == 0) {
    return 0.0f;
  }
  const std::uint32_t seated = visitors < venue->capacity ? visitors : venue->capacity;
  const float ratio = static_cast<float>(seated) / static_cast<float>(venue->capacity);
  const float value = venue->quality01 * ratio * culture.tuning().max_mood_bonus;
  return cap_bonus(value, culture.tuning().max_mood_bonus);
}

} // namespace nd
