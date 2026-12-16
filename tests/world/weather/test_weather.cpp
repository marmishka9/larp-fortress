// tests/world/weather/test_weather.cpp — тесты задач M9-WEATHER-01 и
// M29-WEATHER-02.
//
// Зона: tests/world/weather/** (AGENTS.md §2). Покрытие:
//   * детерминизм от seed и тика, включая прыжок вперёд;
//   * границы дня/сезона (90 дней на сезон, 360 в году);
//   * переходы не чаще transition_min_ticks и не реже transition_max_ticks;
//   * снег только зимой и его отрезок не переходит границу зимы;
//   * дождь чаще весной/осенью, чем летом; буря редка, но случается;
//   * температура/осадки/облачность/ветер в разумных пределах;
//   * set_weather форсирует состояние и даёт детерминированные детали;
//   * влажность почвы: границы 0..1, дождь/буря увлажняют, ясно/жара сушат,
//     детерминизм и независимость от шага tick();
//   * множитель роста культур: границы 0.2..1.5, реакция на влагу, снег/мороз
//     не выше 0.5;
//   * 10k тиков укладываются в 5 мс Debug (acceptance M9-WEATHER-01/M29-WEATHER-02).

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>

#include "weather.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::WeatherConfig make_config(std::uint64_t seed, nd::Tick min_ticks, nd::Tick max_ticks) {
  nd::WeatherConfig config;
  config.seed = seed;
  config.transition_min_ticks = min_ticks;
  config.transition_max_ticks = max_ticks;
  return config;
}

void require_same_state(const nd::WeatherState& lhs, const nd::WeatherState& rhs) {
  REQUIRE(lhs.season == rhs.season);
  REQUIRE(lhs.day == rhs.day);
  REQUIRE(lhs.tick == rhs.tick);
  REQUIRE(lhs.kind == rhs.kind);
  REQUIRE(lhs.wind_x == rhs.wind_x);
  REQUIRE(lhs.wind_y == rhs.wind_y);
  REQUIRE(lhs.precipitation == rhs.precipitation);
  REQUIRE(lhs.temperature_offset_dk == rhs.temperature_offset_dk);
  REQUIRE(lhs.cloud_cover == rhs.cloud_cover);
  REQUIRE(lhs.storm_intensity == rhs.storm_intensity);
}

} // namespace

TEST_CASE("world_weather: deterministic from seed and tick", "[world_weather]") {
  const nd::WeatherConfig config = make_config(1234, 300, 700);

  nd::WeatherSystem first(config);
  nd::WeatherSystem second(config);
  for (nd::Tick now = 0; now < 10'000; ++now) {
    first.tick(now);
    second.tick(now);
  }
  require_same_state(first.state(), second.state());

  // Повторный tick на том же now ничего не меняет.
  const nd::WeatherState snapshot = first.state();
  first.tick(9'999);
  require_same_state(first.state(), snapshot);

  // Прыжок вперёд догоняет все отрезки и даёт то же состояние.
  nd::WeatherSystem jumped(config);
  jumped.tick(9'999);
  require_same_state(jumped.state(), first.state());

  // Другой seed даёт другой ряд состояний.
  nd::WeatherSystem other(make_config(98765, 300, 700));
  nd::WeatherSystem reference(config);
  int differences = 0;
  for (nd::Tick now = 0; now < 10'000; ++now) {
    other.tick(now);
    reference.tick(now);
    if (other.state().kind != reference.state().kind) {
      ++differences;
    }
  }
  REQUIRE(differences > 0);
}

TEST_CASE("world_weather: season follows day boundaries", "[world_weather]") {
  nd::WeatherSystem weather(make_config(7, 600, 2400));

  const nd::Tick ticks_per_day = nd::kWeatherTicksPerDay;
  const nd::Tick ticks_per_season = ticks_per_day * nd::kWeatherDaysPerSeason;

  weather.tick(0);
  REQUIRE(weather.state().day == 0u);
  REQUIRE(weather.state().season == 0u);

  weather.tick(ticks_per_season - 1);
  REQUIRE(weather.state().season == 0u); // последний день весны

  weather.tick(ticks_per_season);
  REQUIRE(weather.state().day == 90u);
  REQUIRE(weather.state().season == 1u); // лето

  weather.tick(ticks_per_season * 2);
  REQUIRE(weather.state().season == 2u); // осень

  weather.tick(ticks_per_season * 3 + 5);
  REQUIRE(weather.state().season == 3u); // зима

  weather.tick(ticks_per_season * 4);
  REQUIRE(weather.state().day == nd::kWeatherDaysPerYear);
  REQUIRE(weather.state().season == 0u); // новый год — снова весна
}

TEST_CASE("world_weather: transitions respect min and max interval", "[world_weather]") {
  const nd::WeatherConfig config = make_config(42, 500, 1200);
  nd::WeatherSystem weather(config);
  weather.tick(0);

  nd::Tick change = weather.next_change_tick();
  int transitions = 0;
  while (change < 200'000) {
    weather.tick(change);
    REQUIRE(weather.segment_start_tick() == change);
    const nd::Tick next = weather.next_change_tick();
    const nd::Tick span = next - change;
    REQUIRE(span >= config.transition_min_ticks);
    REQUIRE(span <= config.transition_max_ticks);
    change = next;
    ++transitions;
  }
  REQUIRE(transitions > 100);
}

TEST_CASE("world_weather: snow only in winter and never crosses the boundary", "[world_weather]") {
  nd::WeatherSystem weather(make_config(2026, 200, 500));
  const nd::Tick limit = 2 * nd::kWeatherDaysPerYear * nd::kWeatherTicksPerDay;

  bool saw_snow = false;
  for (nd::Tick now = 0; now < limit; now += 25) {
    weather.tick(now);
    const nd::WeatherState& state = weather.state();
    if (state.kind != nd::WeatherKind::Snow) {
      continue;
    }
    saw_snow = true;
    REQUIRE(state.season == 3u);
    // Отрезок снега укорочен до конца зимы.
    const nd::Tick winter_end_day =
        (static_cast<nd::Tick>(state.day) / nd::kWeatherDaysPerSeason + 1) *
        nd::kWeatherDaysPerSeason;
    const nd::Tick winter_end = winter_end_day * nd::kWeatherTicksPerDay;
    REQUIRE(weather.next_change_tick() <= winter_end);
  }
  REQUIRE(saw_snow);
}

TEST_CASE("world_weather: seasonal frequencies make rain common and storms rare",
          "[world_weather]") {
  nd::WeatherSystem weather(make_config(31337, 200, 400));
  weather.tick(0);

  std::array<int, nd::kWeatherSeasonsPerYear> total{};
  std::array<int, nd::kWeatherSeasonsPerYear> rain{};
  std::array<int, nd::kWeatherSeasonsPerYear> snow{};
  std::array<int, nd::kWeatherSeasonsPerYear> storm{};

  const nd::Tick limit = 8 * nd::kWeatherDaysPerYear * nd::kWeatherTicksPerDay;
  nd::Tick change = weather.next_change_tick();
  while (change < limit) {
    weather.tick(change);
    const nd::WeatherState& state = weather.state();
    const std::size_t season = state.season;
    ++total[season];
    if (state.kind == nd::WeatherKind::Rain) {
      ++rain[season];
    } else if (state.kind == nd::WeatherKind::Snow) {
      ++snow[season];
    } else if (state.kind == nd::WeatherKind::Storm) {
      ++storm[season];
    }
    change = weather.next_change_tick();
  }

  // Весна и осень дождливее лета.
  REQUIRE(rain[0] > rain[1]);
  REQUIRE(rain[2] > rain[1]);
  // Снег — только зима.
  REQUIRE(snow[0] == 0);
  REQUIRE(snow[1] == 0);
  REQUIRE(snow[2] == 0);
  REQUIRE(snow[3] > 0);
  // Буря случается, но реже дождя.
  const int storms = storm[0] + storm[1] + storm[2] + storm[3];
  const int rains = rain[0] + rain[1] + rain[2] + rain[3];
  REQUIRE(storms > 0);
  REQUIRE(storms < rains);
}

TEST_CASE("world_weather: values stay within documented bounds", "[world_weather]") {
  nd::WeatherSystem weather(make_config(99, 137, 2500));
  const nd::Tick limit = nd::kWeatherDaysPerYear * nd::kWeatherTicksPerDay;

  for (nd::Tick now = 0; now < limit; now += 50) {
    weather.tick(now);
    const nd::WeatherState& state = weather.state();
    REQUIRE(state.season <= 3u);
    REQUIRE(state.day == static_cast<std::uint32_t>(now / nd::kWeatherTicksPerDay));
    REQUIRE(state.precipitation >= 0.0f);
    REQUIRE(state.precipitation <= 1.0f);
    REQUIRE(state.cloud_cover >= 0.0f);
    REQUIRE(state.cloud_cover <= 1.0f);
    REQUIRE(state.storm_intensity >= 0.0f);
    REQUIRE(state.storm_intensity <= 1.0f);
    REQUIRE(state.temperature_offset_dk >= nd::kWeatherMinTemperatureOffsetDk);
    REQUIRE(state.temperature_offset_dk <= nd::kWeatherMaxTemperatureOffsetDk);
    REQUIRE(std::isfinite(state.wind_x));
    REQUIRE(std::isfinite(state.wind_y));
    if (state.kind != nd::WeatherKind::Storm) {
      REQUIRE(state.storm_intensity == 0.0f);
    }
    if (state.kind == nd::WeatherKind::Clear) {
      REQUIRE(state.precipitation == 0.0f);
    }
  }
}

TEST_CASE("world_weather: set_weather overrides the current segment", "[world_weather]") {
  nd::WeatherSystem weather(make_config(5, 600, 2400));
  weather.tick(275 * nd::kWeatherTicksPerDay); // зима
  REQUIRE(weather.state().season == 3u);

  REQUIRE_FALSE(weather.set_weather(nd::WeatherKind::Count));

  REQUIRE(weather.set_weather(nd::WeatherKind::Snow));
  REQUIRE(weather.state().kind == nd::WeatherKind::Snow);
  REQUIRE(weather.precipitation() > 0.0f);
  REQUIRE(weather.state().cloud_cover >= 0.7f);
  REQUIRE(weather.state().storm_intensity == 0.0f);
  REQUIRE(weather.temperature_offset_dk() < 0);

  REQUIRE(weather.set_weather(nd::WeatherKind::Storm));
  REQUIRE(weather.state().storm_intensity > 0.0f);
  REQUIRE(weather.precipitation() > 0.8f);

  // Детали override-погоды детерминированы для одного отрезка.
  REQUIRE(weather.set_weather(nd::WeatherKind::Rain));
  const nd::Vec2f first_wind = weather.wind();
  REQUIRE(weather.set_weather(nd::WeatherKind::Clear));
  REQUIRE(weather.set_weather(nd::WeatherKind::Rain));
  const nd::Vec2f second_wind = weather.wind();
  REQUIRE(first_wind.x == second_wind.x);
  REQUIRE(first_wind.y == second_wind.y);

  REQUIRE(weather.set_weather(nd::WeatherKind::Clear));
  REQUIRE(weather.precipitation() == 0.0f);
  REQUIRE(weather.state().storm_intensity == 0.0f);
  REQUIRE(weather.state().cloud_cover <= 0.25f);
}

TEST_CASE("world_weather: config is sanitised", "[world_weather]") {
  nd::WeatherConfig config;
  config.seed = 1;
  config.transition_min_ticks = 0;
  config.transition_max_ticks = 0;
  nd::WeatherSystem weather(config);
  REQUIRE(weather.config().transition_min_ticks >= 1);
  REQUIRE(weather.config().transition_max_ticks >= weather.config().transition_min_ticks);

  nd::WeatherSystem reversed(make_config(2, 900, 100));
  REQUIRE(reversed.config().transition_max_ticks >= reversed.config().transition_min_ticks);
}

TEST_CASE("world_weather: soil moisture rises with rain and stays bounded", "[world_weather]") {
  nd::WeatherSystem weather(make_config(4242, 600, 600));
  weather.tick(0);
  const float start = weather.soil_moisture();
  REQUIRE(start == nd::kWeatherInitialSoilMoisture);
  REQUIRE(start >= nd::kWeatherSoilMoistureMin);
  REQUIRE(start <= nd::kWeatherSoilMoistureMax);

  // Дождь увлажняет почву.
  REQUIRE(weather.set_weather(nd::WeatherKind::Rain));
  weather.tick(300);
  const float after_rain = weather.soil_moisture();
  REQUIRE(after_rain > start);
  REQUIRE(after_rain <= nd::kWeatherSoilMoistureMax);

  // Буря увлажняет сильнее дождя.
  REQUIRE(weather.set_weather(nd::WeatherKind::Storm));
  weather.tick(500);
  const float after_storm = weather.soil_moisture();
  REQUIRE(after_storm > after_rain);
  REQUIRE(after_storm <= nd::kWeatherSoilMoistureMax);

  // Долгая буря насыщает почву, но не выходит за верхнюю границу.
  nd::WeatherSystem saturated(make_config(4242, 20'000, 20'000));
  saturated.tick(0);
  REQUIRE(saturated.set_weather(nd::WeatherKind::Storm));
  saturated.tick(19'999);
  REQUIRE(saturated.soil_moisture() == nd::kWeatherSoilMoistureMax);

  // Долгая ясная погода высушивает почву до нижней границы.
  nd::WeatherSystem parched(make_config(4242, 20'000, 20'000));
  parched.tick(0);
  REQUIRE(parched.set_weather(nd::WeatherKind::Clear));
  parched.tick(19'999);
  REQUIRE(parched.soil_moisture() == nd::kWeatherSoilMoistureMin);
}

TEST_CASE("world_weather: clear and heat dry the soil", "[world_weather]") {
  nd::WeatherSystem weather(make_config(77, 600, 600));
  // Лето, отрезок начинается ровно на границе: до перехода ещё 600 тиков.
  weather.tick(90 * nd::kWeatherTicksPerDay);
  REQUIRE(weather.state().season == 1u);
  weather.tick(weather.next_change_tick());
  const nd::Tick base = weather.segment_start_tick();
  REQUIRE(weather.next_change_tick() > base + 500);

  REQUIRE(weather.set_weather(nd::WeatherKind::Storm));
  weather.tick(base + 400);
  const float wet = weather.soil_moisture();

  // Ясно и жарко: температура выше нейтральной, почва сохнет.
  REQUIRE(weather.set_weather(nd::WeatherKind::Clear));
  REQUIRE(weather.temperature_offset_dk() > 0);
  weather.tick(base + 500);
  const float dry = weather.soil_moisture();
  REQUIRE(dry < wet);
  REQUIRE(dry >= nd::kWeatherSoilMoistureMin);
}

TEST_CASE("world_weather: crop growth multiplier responds to soil moisture", "[world_weather]") {
  // Сухая почва: ясно много тиков подряд.
  nd::WeatherSystem dry(make_config(21, 20'000, 20'000));
  dry.tick(0);
  REQUIRE(dry.set_weather(nd::WeatherKind::Clear));
  dry.tick(2'000);
  REQUIRE(dry.soil_moisture() < 0.4f);
  const float dry_multiplier = dry.crop_growth_multiplier();

  // Оптимум влаги: дождь до ~0.65, затем ясно на один тик (та же температура).
  nd::WeatherSystem wet(make_config(21, 20'000, 20'000));
  wet.tick(0);
  REQUIRE(wet.set_weather(nd::WeatherKind::Rain));
  wet.tick(400);
  REQUIRE(wet.soil_moisture() > 0.6f);
  REQUIRE(wet.set_weather(nd::WeatherKind::Clear));
  wet.tick(401);
  const float wet_multiplier = wet.crop_growth_multiplier();

  REQUIRE(wet_multiplier > dry_multiplier);
  REQUIRE(wet_multiplier > 1.0f); // оптимум влаги даёт рост выше базового
  REQUIRE(dry_multiplier >= nd::kWeatherCropGrowthMultiplierMin);
  REQUIRE(wet_multiplier <= nd::kWeatherCropGrowthMultiplierMax);
}

TEST_CASE("world_weather: snow and frost cap crop growth at 0.5", "[world_weather]") {
  nd::WeatherSystem winter(make_config(8, 600, 600));
  winter.tick(275 * nd::kWeatherTicksPerDay); // зима
  REQUIRE(winter.state().season == 3u);

  REQUIRE(winter.set_weather(nd::WeatherKind::Snow));
  REQUIRE(winter.temperature_offset_dk() <= nd::kWeatherFrostTemperatureDk);
  const float snow_multiplier = winter.crop_growth_multiplier();
  REQUIRE(snow_multiplier >= nd::kWeatherCropGrowthMultiplierMin);
  REQUIRE(snow_multiplier <= nd::kWeatherCropGrowthFrostMax);

  // Мороз без снега тоже ограничивает рост.
  REQUIRE(winter.set_weather(nd::WeatherKind::Clear));
  REQUIRE(winter.temperature_offset_dk() <= nd::kWeatherFrostTemperatureDk);
  REQUIRE(winter.crop_growth_multiplier() <= nd::kWeatherCropGrowthFrostMax);

  // Снег вне зимы (override мода/скрипта) тоже не даёт роста выше 0.5.
  nd::WeatherSystem spring(make_config(8, 600, 600));
  spring.tick(0);
  REQUIRE(spring.set_weather(nd::WeatherKind::Snow));
  REQUIRE(spring.crop_growth_multiplier() <= nd::kWeatherCropGrowthFrostMax);
}

TEST_CASE("world_weather: moisture and crop multiplier stay within documented bounds",
          "[world_weather]") {
  nd::WeatherSystem weather(make_config(2027, 300, 900));
  const nd::Tick limit = nd::kWeatherDaysPerYear * nd::kWeatherTicksPerDay;

  float min_multiplier = nd::kWeatherCropGrowthMultiplierMax;
  float max_multiplier = nd::kWeatherCropGrowthMultiplierMin;
  for (nd::Tick now = 0; now < limit; now += 37) {
    weather.tick(now);
    const float moisture = weather.soil_moisture();
    const float multiplier = weather.crop_growth_multiplier();
    REQUIRE(std::isfinite(moisture));
    REQUIRE(std::isfinite(multiplier));
    REQUIRE(moisture >= nd::kWeatherSoilMoistureMin);
    REQUIRE(moisture <= nd::kWeatherSoilMoistureMax);
    REQUIRE(multiplier >= nd::kWeatherCropGrowthMultiplierMin);
    REQUIRE(multiplier <= nd::kWeatherCropGrowthMultiplierMax);
    min_multiplier = multiplier < min_multiplier ? multiplier : min_multiplier;
    max_multiplier = multiplier > max_multiplier ? multiplier : max_multiplier;
  }
  // За год множитель заметно меняется от сезона и погоды, а не стоит на месте.
  REQUIRE(max_multiplier - min_multiplier > 0.3f);
}

TEST_CASE("world_weather: soil moisture is deterministic and step independent", "[world_weather]") {
  const nd::WeatherConfig config = make_config(1357, 400, 900);
  nd::WeatherSystem sequential(config);
  for (nd::Tick now = 0; now < 10'000; ++now) {
    sequential.tick(now);
  }

  nd::WeatherSystem jumped(config);
  jumped.tick(9'999);
  REQUIRE(jumped.soil_moisture() == sequential.soil_moisture());
  REQUIRE(jumped.crop_growth_multiplier() == sequential.crop_growth_multiplier());

  // Копия независима и при одинаковых вызовах даёт тот же результат.
  nd::WeatherSystem copy(jumped);
  for (nd::Tick now = 10'000; now < 12'000; ++now) {
    sequential.tick(now);
    copy.tick(now);
  }
  REQUIRE(copy.soil_moisture() == sequential.soil_moisture());
  REQUIRE(copy.crop_growth_multiplier() == sequential.crop_growth_multiplier());

  // Повторный tick на том же тике влажность не меняет.
  const float moisture = sequential.soil_moisture();
  sequential.tick(11'999);
  REQUIRE(sequential.soil_moisture() == moisture);
}

TEST_CASE("world_weather: 10k ticks fit the Debug budget", "[world_weather]") {
  nd::WeatherSystem weather(
      make_config(555, nd::kWeatherDefaultMinTicks, nd::kWeatherDefaultMaxTicks));

  constexpr std::uint64_t kTicks = 10'000;
  const auto start = std::chrono::steady_clock::now();
  for (nd::Tick now = 0; now < kTicks; ++now) {
    weather.tick(now);
  }
  const auto end = std::chrono::steady_clock::now();
  const double elapsed_ms = std::chrono::duration<double, std::milli>(end - start).count();

#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  // Санитайзеры замедляют код в разы: бюджет проверяется в обычной сборке.
  constexpr double kBudgetMs = 50.0;
#else
  constexpr double kBudgetMs = 5.0; // acceptance: 10k тиков < 5 мс Debug
#endif

  std::printf("world_weather: %llu ticks in %.3f ms (budget %.1f ms)\n",
              static_cast<unsigned long long>(kTicks), elapsed_ms, kBudgetMs);
  REQUIRE(elapsed_ms < kBudgetMs);
}
