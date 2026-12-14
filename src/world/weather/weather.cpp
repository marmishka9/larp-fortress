// ---------------------------------------------------------------------------
// src/world/weather/weather.cpp — автомат погоды (M9-WEATHER-01) и влажность
// почвы с множителем роста культур (M29-WEATHER-02).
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

float clamp01(float value) noexcept {
  return std::min(1.0f, std::max(0.0f, value));
}

float clamp_moisture(float value) noexcept {
  return std::min(kWeatherSoilMoistureMax, std::max(kWeatherSoilMoistureMin, value));
}

// Дрейф влажности почвы за тик. Осадки увлажняют, облачность почти нейтральна,
// ясно — сушит; испарение растёт с температурой выше нейтральной. 1200 тиков =
// игровой день: сутки дождя дают примерно +0.4, сутки ясной жары — около -0.26.
float soil_moisture_rate_per_tick(WeatherKind kind, std::int16_t temp_dk) noexcept {
  float rate = 0.0f;
  switch (kind) {
  case WeatherKind::Clear:
    rate = -0.00012f;
    break;
  case WeatherKind::Cloudy:
    rate = -0.00003f;
    break;
  case WeatherKind::Rain:
    rate = 0.00035f;
    break;
  case WeatherKind::Storm:
    rate = 0.00055f;
    break;
  case WeatherKind::Snow:
    // Снег почти не питает почву: влага связана до оттепели.
    rate = 0.00002f;
    break;
  case WeatherKind::Count:
  default:
    rate = 0.0f;
    break;
  }

  // Жара: дополнительное испарение, насыщается к +20 K над нейтралью.
  if (temp_dk > 0) {
    const float heat = std::min(1.0f, static_cast<float>(temp_dk) / 200.0f);
    rate -= 0.0002f * heat;
  }
  return rate;
}

// Вклад влажности в рост: 0.15 на сухой почве, 1.0 около 0.65, 0.6 при
// переувлажнении.
float moisture_growth_factor(float moisture) noexcept {
  constexpr float kOptimal = 0.65f;
  constexpr float kDryFactor = 0.15f;
  constexpr float kWetFactor = 0.6f;
  if (moisture <= kOptimal) {
    return lerp(kDryFactor, 1.0f, clamp01(moisture / kOptimal));
  }
  return lerp(1.0f, kWetFactor, clamp01((moisture - kOptimal) / (1.0f - kOptimal)));
}

// Вклад температуры: 0 ниже -6 °C (деци-кельвины: -60 dk), 1 в комфорте
// [-20, +100] dk, спад до 0.4 при жаре +200 dk.
float temperature_growth_factor(std::int16_t temp_dk) noexcept {
  constexpr float kColdLimit = -60.0f;
  constexpr float kComfortLow = -20.0f;
  constexpr float kComfortHigh = 100.0f;
  constexpr float kHeatLimit = 200.0f;
  constexpr float kHeatMinFactor = 0.4f;
  const float temp = static_cast<float>(temp_dk);
  if (temp <= kColdLimit) {
    return 0.0f;
  }
  if (temp < kComfortLow) {
    return (temp - kColdLimit) / (kComfortLow - kColdLimit);
  }
  if (temp <= kComfortHigh) {
    return 1.0f;
  }
  return lerp(1.0f, kHeatMinFactor, clamp01((temp - kComfortHigh) / (kHeatLimit - kComfortHigh)));
}

// Сезонный вклад: весна — посев, лето — пик, осень — дозревание, зима — покой.
float season_growth_factor(std::uint8_t season) noexcept {
  switch (season % kWeatherSeasonsPerYear) {
  case 0:
    return 1.15f;
  case 1:
    return 1.20f;
  case 2:
    return 0.95f;
  case 3:
    return 0.55f;
  default:
    return 1.0f;
  }
}

// Общий масштаб, чтобы идеальные условия (лето, оптимум влаги и температуры)
// давали верхнюю границу kWeatherCropGrowthMultiplierMax.
constexpr float kCropGrowthScale = 1.25f;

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
  moisture_ = kWeatherInitialSoilMoisture;
  moisture_base_ = kWeatherInitialSoilMoisture;
  moisture_rate_per_tick_ = 0.0f;
  moisture_origin_ = 0;
  has_moisture_segment_ = false;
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
    // Перемотка в прошлое начинает влажность с исходного значения, а не
    // догоняет уже прожитые отрезки.
    moisture_ = kWeatherInitialSoilMoisture;
    moisture_base_ = kWeatherInitialSoilMoisture;
    moisture_rate_per_tick_ = 0.0f;
    moisture_origin_ = 0;
    has_moisture_segment_ = false;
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
  // Влажность: закрываем предыдущий отрезок на его границе параметрами прежнего
  // отрезка, затем новый отсчёт начинается с этой точки. Догон прыжком даёт то
  // же значение, что и последовательный прогон: внутри отрезка формула — чистая
  // функция elapsed.
  if (has_moisture_segment_) {
    const Tick elapsed = start > moisture_origin_ ? start - moisture_origin_ : 0;
    moisture_base_ =
        clamp_moisture(moisture_base_ + moisture_rate_per_tick_ * static_cast<float>(elapsed));
  }
  moisture_origin_ = start;
  moisture_ = moisture_base_;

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

  // Параметры влажности считаются после выбора вида и замены снега на границе
  // зимы, чтобы rate соответствовал фактическому состоянию отрезка.
  moisture_rate_per_tick_ =
      soil_moisture_rate_per_tick(kind_, temperature_offset(season, kind_, temp_jitter_dk_));
  has_moisture_segment_ = true;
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

  // Влажность почвы дрейфует от зафиксированной точки. Для одного и того же now
  // результат одинаковый (tick идемпотентен), прыжок вперёд не отличается от
  // последовательного прогона.
  const Tick elapsed = now > moisture_origin_ ? now - moisture_origin_ : 0;
  moisture_ =
      clamp_moisture(moisture_base_ + moisture_rate_per_tick_ * static_cast<float>(elapsed));
}

float WeatherSystem::crop_growth_multiplier() const noexcept {
  float value = season_growth_factor(state_.season) * moisture_growth_factor(moisture_) *
                temperature_growth_factor(state_.temperature_offset_dk) * kCropGrowthScale;

  // Снег и мороз останавливают рост независимо от влаги и сезона (инвариант
  // задачи M29-WEATHER-02: не выше kWeatherCropGrowthFrostMax).
  if (state_.kind == WeatherKind::Snow ||
      state_.temperature_offset_dk <= kWeatherFrostTemperatureDk) {
    value = std::min(value, kWeatherCropGrowthFrostMax);
  }
  return std::max(kWeatherCropGrowthMultiplierMin,
                  std::min(kWeatherCropGrowthMultiplierMax, value));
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

  // Ребейз влажности на текущий тик параметрами прежнего отрезка: после override
  // влажность не должна зависеть от того, сколько раз и в каком порядке вызывали
  // set_weather() на одном и том же тике.
  const Tick now = state_.tick;
  const Tick elapsed = now > moisture_origin_ ? now - moisture_origin_ : 0;
  moisture_base_ =
      clamp_moisture(moisture_base_ + moisture_rate_per_tick_ * static_cast<float>(elapsed));
  moisture_origin_ = now;
  moisture_ = moisture_base_;
  has_moisture_segment_ = true;

  kind_ = kind;
  // Детали override-погоды детерминированы: тот же отрезок и вид дают те же
  // ветер/облачность/осадки при повторном вызове.
  Rng rng = segment_rng(segment_ ^ 0xA5A5A5A5A5A5A5A5ull);
  fill_details(kind_, rng);

  const std::uint8_t season = season_of_day(static_cast<std::uint32_t>(now / kWeatherTicksPerDay));
  moisture_rate_per_tick_ =
      soil_moisture_rate_per_tick(kind_, temperature_offset(season, kind_, temp_jitter_dk_));

  refresh_state(now);
  return true;
}

} // namespace nd
