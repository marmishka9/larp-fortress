#pragma once

// ---------------------------------------------------------------------------
// src/world/weather/weather.hpp — погода: сезоны, ветер, осадки и влажность
// почвы (M9-WEATHER-01, M29-WEATHER-02).
//
// Зона: src/world/weather/** (AGENTS.md §2). Заголовок внутренний: контракты
// core.hpp/world.hpp не описывают погоду, поэтому `WeatherSystem` — API модуля
// world, а не контракт. Огонь, газ, потребности и растения читают результат
// через state()/temperature_offset_dk()/wind()/precipitation() и не зависят от
// деталей автомата; межмодульных включений из src/<module>/** здесь нет.
//
// Модель:
//   * погода детерминирована от WeatherConfig::seed и номера отрезка; tick(now)
//     можно вызывать на любой Tick, и состояние совпадёт с последовательным
//     прогоном от нуля (ленивый догон отрезков);
//   * отрезок погоды длится [transition_min_ticks, transition_max_ticks]
//     базовых тиков, поэтому смена состояния не чаще min и не реже max;
//   * сезон выводится из дня: 1 день = kWeatherTicksPerDay тиков (1200 при
//     20 Гц, как у Clock), 90 дней в сезоне, 360 дней в году; сезоны
//     0 = весна, 1 = лето, 2 = осень, 3 = зима;
//   * снег выбирается только зимой и его отрезок не переходит границу зимы:
//     длительность укорачивается до конца сезона (но не ниже min), а если до
//     границы осталось меньше min, снег заменяется облачностью;
//   * дождь чаще весной и осенью, летом суше, буря редка во всех сезонах;
//   * temperature_offset_dk — сдвиг температуры воздуха в деци-кельвинах,
//     [-kWeatherMaxTemperatureOffsetDk, +kWeatherMaxTemperatureOffsetDk];
//     precipitation/cloud_cover/storm_intensity — [0, 1];
//   * ветер — м/с в осях x/y (мировые оси, +x/ +y);
//   * soil_moisture — влажность почвы 0..1 для ферм: растёт от rain/storm,
//     падает в clear/heat; дрейф линеен от параметров отрезка, а точка отсчёта
//     ставится на границе отрезка или на set_weather(). Поэтому значение зависит
//     только от погоды и тика, но не от того, какими шагами вызывали tick();
//   * crop_growth_multiplier — множитель роста культур 0.2..1.5 от влажности,
//     температуры и сезона; снег и мороз ограничивают его 0.5. Чистая функция
//     снимка состояния, побочных эффектов нет.
//
// Память: состояние — POD-поля системы, в тике не аллоцирует; догон отрезков
// стоит O(число пропущенных отрезков), обычный тик — O(1).
//
// Сборка: cmake --build build/tasks/M9-WEATHER-01 --target world_weather
// Тесты:  ctest --test-dir build/tasks/M9-WEATHER-01 -R weather
// ---------------------------------------------------------------------------

#include <cstdint>

#include "contracts/core.hpp"

namespace nd {

// 1 день = 1200 тиков при 20 Гц (contracts/core.hpp Clock, docs/SPEC.md §3).
inline constexpr std::uint32_t kWeatherTicksPerDay = 1200;

// Календарь погоды не зависит от месяцев Clock: 90 дней на сезон, 360 в году.
inline constexpr std::uint32_t kWeatherDaysPerSeason = 90;
inline constexpr std::uint32_t kWeatherSeasonsPerYear = 4;
inline constexpr std::uint32_t kWeatherDaysPerYear =
    kWeatherDaysPerSeason * kWeatherSeasonsPerYear; // 360

// Границы длительности одного отрезка погоды по умолчанию: от половины до двух
// игровых дней. Смена состояния гарантированно не чаще min и не реже max.
inline constexpr Tick kWeatherDefaultMinTicks = 600;  // 0,5 дня
inline constexpr Tick kWeatherDefaultMaxTicks = 2400; // 2 дня

// Границы temperature_offset_dk (деци-кельвины).
inline constexpr std::int16_t kWeatherMinTemperatureOffsetDk = -200;
inline constexpr std::int16_t kWeatherMaxTemperatureOffsetDk = 200;

// Влажность почвы и рост культур (M29-WEATHER-02). Влажность нормирована в
// 0..1: начальное значение нового мира — 0.55 (умеренно влажно). Множитель
// роста культур меняется в 0.2..1.5; снег и мороз не дают выше 0.5.
inline constexpr float kWeatherSoilMoistureMin = 0.0f;
inline constexpr float kWeatherSoilMoistureMax = 1.0f;
inline constexpr float kWeatherInitialSoilMoisture = 0.55f;
inline constexpr float kWeatherCropGrowthMultiplierMin = 0.2f;
inline constexpr float kWeatherCropGrowthMultiplierMax = 1.5f;
inline constexpr std::int16_t kWeatherFrostTemperatureDk = -50;
inline constexpr float kWeatherCropGrowthFrostMax = 0.5f;

// Состояние неба. Порядок — часть внутреннего API зоны; новые значения
// добавлять перед Count.
enum class WeatherKind : std::uint8_t {
  Clear = 0,  // ясно
  Cloudy = 1, // облачно, без существенных осадков
  Rain = 2,   // дождь
  Storm = 3,  // гроза/буря
  Snow = 4,   // снег (только зимой при естественных переходах)
  Count = 5,
};

// Снимок погоды на конкретный тик. Владелец — WeatherSystem; state() отдаёт
// ссылку, валидную до следующего tick()/set_weather()/reset().
struct WeatherState {
  std::uint8_t season = 0; // 0..3: весна/лето/осень/зима
  std::uint32_t day = 0;   // абсолютный день от tick 0
  Tick tick = 0;           // тик, на который посчитано состояние
  WeatherKind kind = WeatherKind::Clear;
  float wind_x = 0.0f;                    // м/с по мировой оси x
  float wind_y = 0.0f;                    // м/с по мировой оси y
  float precipitation = 0.0f;             // 0..1
  std::int16_t temperature_offset_dk = 0; // -200..+200
  float cloud_cover = 0.0f;               // 0..1
  float storm_intensity = 0.0f;           // 0..1, 0 для не-бури
};

// Настройки автомата. Меняются между тиками, в тике только читаются.
struct WeatherConfig {
  std::uint64_t seed = 0;
  Tick transition_min_ticks = kWeatherDefaultMinTicks;
  Tick transition_max_ticks = kWeatherDefaultMaxTicks;
};

// Сезон по абсолютному дню (0..3). 90 дней на сезон, 360 в году.
constexpr std::uint8_t season_of_day(std::uint32_t day) noexcept {
  return static_cast<std::uint8_t>((day / kWeatherDaysPerSeason) % kWeatherSeasonsPerYear);
}

// Детерминированный автомат погоды. Копируется по значению: после копии оба
// экземпляра независимы и дают одинаковый результат при одинаковых вызовах.
class WeatherSystem {
public:
  WeatherSystem() = default;
  explicit WeatherSystem(const WeatherConfig& config) noexcept {
    set_config(config);
  }

  // --- настройка -----------------------------------------------------------
  // Санитизация: min >= 1, max >= min, обе границы влезают в int для Rng.
  // Сбрасывает расписание; seed сохраняется.
  void set_config(const WeatherConfig& config) noexcept;
  const WeatherConfig& config() const noexcept {
    return config_;
  }

  // --- управление ----------------------------------------------------------
  // Продвигает погоду к тику now. Идемпотентно для одного и того же now:
  // повторный вызов не меняет состояние. Прыжок вперёд догоняет все
  // пропущенные отрезки, поэтому результат равен последовательному прогону.
  void tick(Tick now);

  // Сбрасывает расписание и состояние (новый мир). config/seed сохраняются.
  void reset() noexcept;

  // Принудительно задаёт погоду текущего отрезка (тесты, моды, скрипты сцены).
  // Расписание перехода не меняется. false для WeatherKind::Count/невалидного
  // значения. Snow разрешён и вне зимы — это осознанный override мода;
  // естественные переходы снег вне зимы не выбирают.
  bool set_weather(WeatherKind kind) noexcept;

  // --- состояние -----------------------------------------------------------
  const WeatherState& state() const noexcept {
    return state_;
  }
  std::int16_t temperature_offset_dk() const noexcept {
    return state_.temperature_offset_dk;
  }
  float precipitation() const noexcept {
    return state_.precipitation;
  }
  Vec2f wind() const noexcept {
    return Vec2f{state_.wind_x, state_.wind_y};
  }

  // Влажность почвы 0..1 (M29-WEATHER-02). Растёт от rain/storm, падает в
  // clear/heat, ограничена kWeatherSoilMoistureMin..kWeatherSoilMoistureMax.
  // Обновляется в tick() и при set_weather(); детерминирована от seed и тика.
  float soil_moisture() const noexcept {
    return moisture_;
  }

  // Множитель роста культур 0.2..1.5 от влажности, температуры и сезона
  // (M29-WEATHER-02). Снег и мороз (temperature_offset_dk <=
  // kWeatherFrostTemperatureDk) ограничивают значение kWeatherCropGrowthFrostMax.
  // Чистая функция снимка: систему не меняет.
  float crop_growth_multiplier() const noexcept;

  // Отладочные/тестовые аксессоры расписания.
  std::uint64_t segment_index() const noexcept {
    return segment_;
  }
  Tick segment_start_tick() const noexcept {
    return segment_start_;
  }
  Tick next_change_tick() const noexcept {
    return next_change_;
  }

private:
  Rng segment_rng(std::uint64_t salt) const noexcept;
  void enter_segment(Tick start) noexcept;
  void fill_details(WeatherKind kind, Rng& rng) noexcept;
  static WeatherKind pick_kind(Rng& rng, std::uint8_t season) noexcept;
  static std::int16_t temperature_offset(std::uint8_t season, WeatherKind kind,
                                         std::int16_t jitter_dk) noexcept;
  void refresh_state(Tick now) noexcept;

  WeatherConfig config_{};
  WeatherState state_{};

  bool initialized_ = false;
  std::uint64_t segment_ = 0;
  Tick segment_start_ = 0;
  Tick next_change_ = 0;

  // Параметры текущего отрезка (kind_ и производные величины).
  WeatherKind kind_ = WeatherKind::Clear;
  float wind_x_ = 0.0f;
  float wind_y_ = 0.0f;
  float precipitation_ = 0.0f;
  float cloud_cover_ = 0.0f;
  float storm_intensity_ = 0.0f;
  std::int16_t temp_jitter_dk_ = 0;

  // Влажность почвы (M29-WEATHER-02): moisture_base_ зафиксирована на
  // moisture_origin_, внутри отрезка значение линейно дрейфует с
  // moisture_rate_per_tick_. Так tick(now) остаётся идемпотентным и не зависит
  // от шага вызовов.
  float moisture_ = kWeatherInitialSoilMoisture;
  float moisture_base_ = kWeatherInitialSoilMoisture;
  float moisture_rate_per_tick_ = 0.0f;
  Tick moisture_origin_ = 0;
  bool has_moisture_segment_ = false;
};

} // namespace nd
