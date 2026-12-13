// ---------------------------------------------------------------------------
// src/world/weather/weather.cpp — автомат погоды (M9-WEATHER-01).
//
// Зона: src/world/weather/** (AGENTS.md §2). См. weather.hpp — модель.
//
// Реализация без аллокаций: состояние живёт в полях системы. Каждый отрезок
// погоды имеет собственный поток Rng, выведенный из seed и номера отрезка,
// поэтому tick(now) детерминирован и не зависит от того, вызывали ли
// промежуточные тики. Прыжок вперёд догоняет отрезки циклом — их не больше
// (now / transition_min_ticks), а в обычной симуляции переход происходит
// редко.
// ---------------------------------------------------------------------------

#include "weather.hpp"

#include <algorithm>
#include <cstdint>

namespace nd {

namespace {

// Смешивание seed и номера отрезка в независимый поток. SplitMix64-шаг;
// константы — референсные, потоки соседних отрезков не коррелируют.
constexpr std::uint64_t kSegmentGamma = 0x9E3779B97F4A7C15ull;

std::uint64_t mix64(std::uint64_t value) noexcept {
  value += kSegmentGamma;
  value = (value ^ (value >> 30u)) * 0xBF58476D1CE4E5B9ull;
  value = (value ^ (value >> 27u)) * 0x94D049BB133111EBull;
  return value ^ (value >> 31u);
}

float lerp(float lo, float hi, float t) noexcept {
  return lo + (hi - lo) * t;
}

// Относительные веса состояний по сезонам (0=весна, 1=лето, 2=осень,
// 3=зима). Дождь чаще весной/осенью, летом суше; буря редка; снег — только
// зима.
struct KindWeights {
  std::uint32_t clear;
  std::uint32_t cloudy;
  std::uint32_t rain;
  std::uint32_t storm;
  std::uint32_t snow;
};

constexpr KindWeights kSeasonWeights[kWeatherSeasonsPerYear] = {
    {30, 35, 28, 7, 0},  // весна
    {45, 30, 18, 7, 0},  // лето
    {20, 35, 32, 6, 0},  // осень
    {18, 32, 10, 3, 37}, // зима
};

} // namespace

// ---------------------------------------------------------------------------
// Настройка
// ---------------------------------------------------------------------------

void WeatherSystem::set_config(const WeatherConfig& config) noexcept {
  config_ = config;
  constexpr Tick kMaxSpan = 0x7FFFFFFF; // Rng::range работает с int
  if (config_.transition_min_ticks < 1) {
    config_.transition_min_ticks = 1;
  }
  if (config_.transition_min_ticks > kMaxSpan) {
    config_.transition_min_ticks = kMaxSpan;
  }
  if (config_.transition_max_ticks > kMaxSpan) {
    config_.transition_max_ticks = kMaxSpan;
  }
  if (config_.transition_max_ticks < config_.transition_min_ticks) {
    config_.transition_max_ticks = config_.transition_min_ticks;
  }
  reset();
}

void WeatherSystem::reset() noexcept {
  initialized_ = false;
  segment_ = 0;
  segment_start_ = 0;
  next_change_ = 0;
  kind_ = WeatherKind::Clear;
  wind_x_ = 0.0f;
  wind_y_ = 0.0f;
  precipitation_ = 0.0f;
  cloud_cover_ = 0.0f;
  storm_intensity_ = 0.0f;
  temp_jitter_dk_ = 0;
  state_ = WeatherState{};
}

// ---------------------------------------------------------------------------
// Автомат
// ---------------------------------------------------------------------------

void WeatherSystem::tick(Tick now) {
  if (!initialized_ || now < segment_start_) {
    initialized_ = true;
    segment_ = 0;
    segment_start_ = 0;
    enter_segment(0);
  }
  while (now >= next_change_) {
    const Tick start = next_change_;
    ++segment_;
    enter_segment(start);
  }
  refresh_state(now);
}

Rng WeatherSystem::segment_rng(std::uint64_t salt) const noexcept {
  Rng rng{};
  rng.state = mix64(config_.seed ^ (salt * kSegmentGamma));
  return rng;
}

void WeatherSystem::enter_segment(Tick start) noexcept {
  segment_start_ = start;
  Rng rng = segment_rng(segment_);

  const Tick day = start / kWeatherTicksPerDay;
  const std::uint8_t season = season_of_day(static_cast<std::uint32_t>(day));
  kind_ = pick_kind(rng, season);
  fill_details(kind_, rng);

  Tick span = static_cast<Tick>(rng.range(static_cast<int>(config_.transition_min_ticks),
                                          static_cast<int>(config_.transition_max_ticks)));

  // Снег не должен пересекать границу зимы, иначе состояние «снег» окажется в
  // весне. Укорачиваем отрезок до конца сезона, но не ниже min; если до
  // границы меньше min, снег заменяется облачностью.
  if (kind_ == WeatherKind::Snow) {
    const Tick winter_end_day = (day / kWeatherDaysPerSeason + 1) * kWeatherDaysPerSeason;
    const Tick winter_end = winter_end_day * kWeatherTicksPerDay;
    const Tick remaining = winter_end > start ? winter_end - start : 0;
    if (season != 3 || remaining < config_.transition_min_ticks) {
      kind_ = WeatherKind::Cloudy;
      fill_details(kind_, rng);
    } else if (span > remaining) {
      span = remaining;
    }
  }

  next_change_ = start + span;
}

WeatherKind WeatherSystem::pick_kind(Rng& rng, std::uint8_t season) noexcept {
  const KindWeights& weights = kSeasonWeights[season % kWeatherSeasonsPerYear];
  const std::uint32_t total =
      weights.clear + weights.cloudy + weights.rain + weights.storm + weights.snow;
  const int roll = rng.range(0, static_cast<int>(total) - 1);

  int limit = static_cast<int>(weights.clear);
  if (roll < limit) {
    return WeatherKind::Clear;
  }
  limit += static_cast<int>(weights.cloudy);
  if (roll < limit) {
    return WeatherKind::Cloudy;
  }
  limit += static_cast<int>(weights.rain);
  if (roll < limit) {
    return WeatherKind::Rain;
  }
  limit += static_cast<int>(weights.storm);
  if (roll < limit) {
    return WeatherKind::Storm;
  }
  if (weights.snow > 0) {
    return WeatherKind::Snow;
  }
  return WeatherKind::Cloudy;
}

void WeatherSystem::fill_details(WeatherKind kind, Rng& rng) noexcept {
  float wind_lo = 0.4f;
  float wind_hi = 1.4f;
  storm_intensity_ = 0.0f;

  switch (kind) {
  case WeatherKind::Clear:
    cloud_cover_ = lerp(0.05f, 0.25f, rng.next_float());
    precipitation_ = 0.0f;
    wind_lo = 0.4f;
    wind_hi = 1.4f;
    break;
  case WeatherKind::Cloudy:
    cloud_cover_ = lerp(0.55f, 0.85f, rng.next_float());
    precipitation_ = lerp(0.0f, 0.05f, rng.next_float());
    wind_lo = 0.8f;
    wind_hi = 2.2f;
    break;
  case WeatherKind::Rain:
    cloud_cover_ = lerp(0.75f, 0.95f, rng.next_float());
    precipitation_ = lerp(0.45f, 0.95f, rng.next_float());
    wind_lo = 1.2f;
    wind_hi = 3.2f;
    break;
  case WeatherKind::Storm:
    cloud_cover_ = lerp(0.9f, 1.0f, rng.next_float());
    precipitation_ = lerp(0.85f, 1.0f, rng.next_float());
    storm_intensity_ = lerp(0.5f, 1.0f, rng.next_float());
    wind_lo = 3.5f;
    wind_hi = 7.0f;
    break;
  case WeatherKind::Snow:
    cloud_cover_ = lerp(0.7f, 0.92f, rng.next_float());
    precipitation_ = lerp(0.3f, 0.8f, rng.next_float());
    wind_lo = 0.6f;
    wind_hi = 2.0f;
    break;
  case WeatherKind::Count:
  default:
    cloud_cover_ = 0.0f;
    precipitation_ = 0.0f;
    break;
  }

  const float magnitude = lerp(wind_lo, wind_hi, rng.next_float());
  wind_x_ = (rng.next_float() * 2.0f - 1.0f) * magnitude;
  wind_y_ = (rng.next_float() * 2.0f - 1.0f) * magnitude;
  temp_jitter_dk_ = static_cast<std::int16_t>(rng.range(-20, 20));
}

std::int16_t WeatherSystem::temperature_offset(std::uint8_t season, WeatherKind kind,
                                               std::int16_t jitter_dk) noexcept {
  int season_base = 0;
  switch (season % kWeatherSeasonsPerYear) {
  case 0:
    season_base = 0; // весна
    break;
  case 1:
    season_base = 70; // лето
    break;
  case 2:
    season_base = -25; // осень
    break;
  case 3:
    season_base = -110; // зима
    break;
  default:
    season_base = 0;
    break;
  }

  int kind_base = 0;
  switch (kind) {
  case WeatherKind::Clear:
    kind_base = 30;
    break;
  case WeatherKind::Cloudy:
    kind_base = 5;
    break;
  case WeatherKind::Rain:
    kind_base = -35;
    break;
  case WeatherKind::Storm:
    kind_base = -45;
    break;
  case WeatherKind::Snow:
    kind_base = -55;
    break;
  case WeatherKind::Count:
  default:
    kind_base = 0;
    break;
  }

  const int value = season_base + kind_base + static_cast<int>(jitter_dk);
  const int clamped = std::max(static_cast<int>(kWeatherMinTemperatureOffsetDk),
                               std::min(static_cast<int>(kWeatherMaxTemperatureOffsetDk), value));
  return static_cast<std::int16_t>(clamped);
}

void WeatherSystem::refresh_state(Tick now) noexcept {
  state_.tick = now;
  const std::uint32_t day = static_cast<std::uint32_t>(now / kWeatherTicksPerDay);
  state_.day = day;
  state_.season = season_of_day(day);
  state_.kind = kind_;
  state_.wind_x = wind_x_;
  state_.wind_y = wind_y_;
  state_.precipitation = precipitation_;
  state_.cloud_cover = cloud_cover_;
  state_.storm_intensity = storm_intensity_;
  state_.temperature_offset_dk = temperature_offset(state_.season, kind_, temp_jitter_dk_);
}

bool WeatherSystem::set_weather(WeatherKind kind) noexcept {
  if (static_cast<std::uint8_t>(kind) >= static_cast<std::uint8_t>(WeatherKind::Count)) {
    return false;
  }
  if (!initialized_) {
    initialized_ = true;
    segment_ = 0;
    segment_start_ = 0;
    enter_segment(0);
  }
  kind_ = kind;
  // Детали override-погоды детерминированы: тот же отрезок и вид дают те же
  // ветер/облачность/осадки при повторном вызове.
  Rng rng = segment_rng(segment_ ^ 0xA5A5A5A5A5A5A5A5ull);
  fill_details(kind_, rng);
  refresh_state(state_.tick);
  return true;
}

} // namespace nd
