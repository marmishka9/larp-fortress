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

// Стоимость содержания: 0..kMaxUpkeep. NaN и отрицательные -> 0, +inf ->
// kMaxUpkeep, чтобы кеш daily_upkeep не становился бесконечным.
float clamp_upkeep(float value) noexcept {
  if (!(value > 0.0f)) {
    return 0.0f;
  }
  return value > kMaxUpkeep ? kMaxUpkeep : value;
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

// Сырой (без дневного бюджета) бонус посещаемости места. quality01 и
// min(visitors, capacity)/capacity лежат в 0..1, поэтому результат уже не
// больше max_mood_bonus. Использует кеш quality_per_capacity, чтобы не делить
// в горячем цикле.
float raw_attendance(const CultureTuning& tuning, const Venue& venue,
                     std::uint32_t visitors) noexcept {
  if (!(venue.quality_per_capacity > 0.0f) || visitors == 0) {
    return 0.0f;
  }
  const std::uint32_t seated = visitors < venue.capacity ? visitors : venue.capacity;
  return venue.quality_per_capacity * static_cast<float>(seated) * tuning.max_mood_bonus;
}

// Пересчитывает кеш quality01 / capacity после смены качества, вместимости или
// активности. Неактивное место и нулевая вместимость дают 0, поэтому горячий
// цикл посещаемости проверяет только этот кеш.
void refresh_attendance_rate(Venue& venue) noexcept {
  venue.quality_per_capacity = (!venue.active || venue.capacity == 0)
                                   ? 0.0f
                                   : venue.quality01 / static_cast<float>(venue.capacity);
}

} // namespace

CultureSystem::CultureSystem(CultureTuning tuning) noexcept : tuning_(sanitize(tuning)) {}

void CultureSystem::set_tuning(CultureTuning tuning) noexcept {
  tuning_ = sanitize(tuning);
  // Намеренно не клампим attendance_used_ вниз под сжавшийся бюджет: иначе
  // set_tuning(max вниз) → set_tuning(max вверх) в те же сутки выдал бы
  // бюджет посещаемости второй раз. attendance_used()/remaining() сами
  // показывают 0, пока сжатый max меньше уже выданного.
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
  venue.upkeep = clamp_upkeep(upkeep);
  venue.active = true;
  refresh_attendance_rate(venue);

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
    refresh_attendance_rate(*venue);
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
  refresh_attendance_rate(*venue);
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
  refresh_attendance_rate(*venue);
  return true;
}

bool CultureSystem::set_capacity(VenueId id, std::uint32_t capacity) noexcept {
  Venue* venue = find_venue(id);
  if (venue == nullptr) {
    return false;
  }
  venue->capacity = capacity;
  refresh_attendance_rate(*venue);
  return true;
}

bool CultureSystem::set_upkeep(VenueId id, float upkeep) noexcept {
  Venue* venue = find_venue(id);
  if (venue == nullptr) {
    return false;
  }
  const float next = clamp_upkeep(upkeep);
  if (venue->active) {
    // Кеш держит только активные места: корректируем его дельтой, не пересчётом
    // всех мест, чтобы set_upkeep оставался O(1).
    active_upkeep_ += next - venue->upkeep;
  }
  venue->upkeep = next;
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

CultureBonus CultureSystem::compute_daily_bonus(std::uint32_t pop) const noexcept {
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

CultureBonus CultureSystem::daily_bonus(std::uint32_t pop) noexcept {
  const CultureBonus bonus = compute_daily_bonus(pop);
  // Регистрируем применённый дневной mood: именно он ограничивает
  // посещаемость, даже если после этого игрок отключит/снесёт место или
  // поменяет тюнинг. Максимум за окно до старта дня: лишний вызов после
  // мутации (например, из сводки/статуса) не поднимет бюджет задним числом.
  if (!booked_daily_valid_ || bonus.mood_delta > booked_daily_mood_) {
    booked_daily_mood_ = bonus.mood_delta;
  }
  booked_daily_valid_ = true;
  return bonus;
}

// --- посещаемость и дневной бюджет ---------------------------------------

void CultureSystem::ensure_day(std::uint32_t day) noexcept {
  if (attendance_day_started_ && day == attendance_day_) {
    return;
  }
  attendance_day_ = day;
  attendance_day_started_ = true;
  attendance_used_ = 0.0f;
  // Фиксируем дневной mood на старте дня. Если daily_bonus(pop) уже звали в
  // этом тике, берём его результат; иначе (вызывающий не звал daily_bonus) —
  // текущий расчёт, чтобы старые вызовы без daily_bonus работали как прежде.
  attendance_day_daily_mood_ =
      booked_daily_valid_ ? booked_daily_mood_ : compute_daily_bonus(1).mood_delta;
  booked_daily_valid_ = false;
  booked_daily_mood_ = 0.0f;
}

void CultureSystem::begin_day(std::uint32_t day) noexcept {
  ensure_day(day);
}

float CultureSystem::budget_daily_mood() const noexcept {
  if (attendance_day_started_) {
    return attendance_day_daily_mood_;
  }
  if (booked_daily_valid_) {
    return booked_daily_mood_;
  }
  return compute_daily_bonus(1).mood_delta;
}

float CultureSystem::attendance_budget() const noexcept {
  // Бюджет = max − зафиксированный (применённый) дневной mood. Суммарный mood
  // культуры за сутки <= max_mood_bonus при любых мутациях мест/тюнинга.
  const float daily_mood = budget_daily_mood();
  if (!(tuning_.max_mood_bonus > daily_mood)) {
    return 0.0f;
  }
  return tuning_.max_mood_bonus - daily_mood;
}

float CultureSystem::attendance_used() const noexcept {
  const float budget = attendance_budget();
  return attendance_used_ < budget ? attendance_used_ : budget;
}

float CultureSystem::attendance_remaining() const noexcept {
  const float budget = attendance_budget();
  if (!(budget > attendance_used_)) {
    return 0.0f;
  }
  return budget - attendance_used_;
}

float CultureSystem::grant_attendance(float raw) noexcept {
  if (!(raw > 0.0f)) {
    return 0.0f;
  }
  const float remaining = attendance_remaining();
  const float granted = raw < remaining ? raw : remaining;
  if (!(granted > 0.0f)) {
    return 0.0f;
  }
  attendance_used_ += granted;
  return granted;
}

float CultureSystem::attendance_preview(VenueId id, std::uint32_t visitors) const noexcept {
  const Venue* venue = find_venue(id);
  if (venue == nullptr) {
    return 0.0f;
  }
  return raw_attendance(tuning_, *venue, visitors);
}

float CultureSystem::attendance_bonus(std::uint32_t day, VenueId id,
                                      std::uint32_t visitors) noexcept {
  ensure_day(day);
  const Venue* venue = find_venue(id);
  if (venue == nullptr) {
    return 0.0f;
  }
  return grant_attendance(raw_attendance(tuning_, *venue, visitors));
}

float CultureSystem::attendance_for_day(std::uint32_t day,
                                        std::span<const std::uint32_t> visitors) noexcept {
  ensure_day(day);
  const float remaining = attendance_remaining();
  if (!(remaining > 0.0f)) {
    // Бюджет дня уже исчерпан — сканировать места незачем.
    return 0.0f;
  }

  // Жадное списание по местам даёт в сумме ровно min(sum(raw), remaining),
  // поэтому весь проход можно свести к одной сумме и одному клампу. Формула
  // повторяет raw_attendance: sum(quality01 * seated / capacity) * max_bonus,
  // без делений и вызовов на каждое место. Это горячий цикл перф-сцены
  // (1000 мест x 1000 дней), поэтому данные и границы вынесены из цикла.
  const Venue* venues = venues_.data();
  const std::size_t venue_count = venues_.size();
  const std::uint32_t* counts = visitors.data();
  const std::size_t visitor_count = visitors.size() < venue_count ? visitors.size() : venue_count;

  float unit_sum = 0.0f; // sum(quality01 * seated / capacity)
  for (std::size_t i = 0; i < visitor_count; ++i) {
    const Venue& venue = venues[i];
    if (!venue.active || venue.capacity == 0) {
      continue;
    }
    const std::uint32_t count = counts[i];
    if (count == 0) {
      continue;
    }
    const std::uint32_t seated = count < venue.capacity ? count : venue.capacity;
    unit_sum += venue.quality_per_capacity * static_cast<float>(seated);
  }

  const float raw_total = unit_sum * tuning_.max_mood_bonus;
  const float granted = raw_total < remaining ? raw_total : remaining;
  if (granted > 0.0f) {
    attendance_used_ += granted;
  }
  return granted;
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
  attendance_day_ = 0;
  attendance_used_ = 0.0f;
  attendance_day_started_ = false;
  attendance_day_daily_mood_ = 0.0f;
  booked_daily_mood_ = 0.0f;
  booked_daily_valid_ = false;
}

// --- содержание -----------------------------------------------------------

float daily_upkeep(const CultureSystem& culture) noexcept {
  return culture.active_upkeep();
}

} // namespace nd
