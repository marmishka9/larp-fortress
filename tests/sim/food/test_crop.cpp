// tests/sim/food/test_crop.cpp — тесты M28-FOOD-02 (зона tests/sim/food/**).
//
// Покрытие:
//   * рост культуры от воды/почвы/погоды и зажим growth в 0..1;
//   * созревание ровно один раз: флаг matured отмечает только переход;
//   * сбор урожая ровно один раз, сброс в «не посеяно» и повторный посев;
//   * гибель от мороза (на любой стадии) и от засухи по порогам;
//   * детерминированный no-op для пустой/мёртвой грядки и мусорного dt;
//   * бюджет: 1000 грядок на тик < 1 мс в Debug.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

#include "crop.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

bool close_to(float actual, float expected, float eps) {
  const float diff = actual - expected;
  return diff <= eps && diff >= -eps;
}

float nan_value() {
  return std::numeric_limits<float>::quiet_NaN();
}

// Сажает культуру и двигает её на days идеальных суток.
void grow_ideal(nd::CropState& crop, float days) {
  nd::CropClimate ideal;
  nd::tick_crop(crop, ideal, days);
}

} // namespace

TEST_CASE("sim_food: crop grows from water/soil/weather and clamps at 0..1", "[sim_food][crop]") {
  nd::CropClimate ideal;
  REQUIRE(ideal.temp_dk == static_cast<float>(nd::kRoomTemperatureDk));

  // Пустая грядка не растёт: planted_tick == 0 — признак «не посеяно».
  nd::CropState crop;
  REQUIRE_FALSE(crop.planted());
  REQUIRE(nd::tick_crop(crop, ideal, 1.0f).growth_delta == 0.0f);
  REQUIRE(crop.growth == 0.0f);
  REQUIRE_FALSE(nd::plant_crop(crop, 0));
  REQUIRE_FALSE(crop.planted());

  // Посев в тик 100: сутки идеала дают номинал growth_per_day.
  REQUIRE(nd::plant_crop(crop, 100));
  REQUIRE(crop.planted());
  REQUIRE(crop.planted_tick == 100);
  const nd::CropTickResult first = nd::tick_crop(crop, ideal, 1.0f);
  REQUIRE(close_to(first.growth_delta, 0.1f, 1e-6f));
  REQUIRE(close_to(crop.growth, 0.1f, 1e-6f));
  REQUIRE_FALSE(first.matured);
  REQUIRE_FALSE(first.died);
  REQUIRE_FALSE(crop.mature);

  // Половина воды — половина скорости: рост монотонен по воде.
  nd::CropClimate half_water = ideal;
  half_water.water = 0.5f;
  REQUIRE(close_to(nd::tick_crop(crop, half_water, 1.0f).growth_delta, 0.05f, 1e-6f));
  REQUIRE(close_to(crop.growth, 0.15f, 1e-6f));

  // Половина почвы — тоже половина скорости.
  nd::CropClimate half_soil = ideal;
  half_soil.soil = 0.5f;
  REQUIRE(close_to(nd::tick_crop(crop, half_soil, 1.0f).growth_delta, 0.05f, 1e-6f));
  REQUIRE(close_to(crop.growth, 0.2f, 1e-6f));

  // Погода: 0 — рост стоит, 2 — зажимается до 1 (не разгоняет культуру).
  nd::CropClimate calm = ideal;
  calm.weather_growth_mult = 0.0f;
  REQUIRE(nd::tick_crop(crop, calm, 1.0f).growth_delta == 0.0f);
  REQUIRE(close_to(crop.growth, 0.2f, 1e-6f));

  nd::CropClimate storm = ideal;
  storm.weather_growth_mult = 2.0f;
  REQUIRE(close_to(nd::tick_crop(crop, storm, 1.0f).growth_delta, 0.1f, 1e-6f));

  // Огромный шаг не выносит growth за верхнюю границу и не даёт больше 1.
  nd::CropState fast;
  REQUIRE(nd::plant_crop(fast, 1));
  const nd::CropTickResult jump = nd::tick_crop(fast, ideal, 1.0e6f);
  REQUIRE(jump.matured);
  REQUIRE(fast.mature);
  REQUIRE(fast.growth == 1.0f);
  REQUIRE_FALSE(fast.dead);
  REQUIRE(jump.growth_delta <= 1.0f);
}

TEST_CASE("sim_food: crop matures exactly once", "[sim_food][crop]") {
  nd::CropState crop;
  REQUIRE(nd::plant_crop(crop, 7));

  nd::CropClimate ideal;
  int matured_count = 0;
  int first_matured_step = -1;
  for (int step = 0; step < 100; ++step) {
    const nd::CropTickResult result = nd::tick_crop(crop, ideal, 0.25f);
    if (result.matured) {
      ++matured_count;
      if (first_matured_step < 0) {
        first_matured_step = step;
      }
    }
    REQUIRE(crop.growth >= 0.0f);
    REQUIRE(crop.growth <= 1.0f);
  }

  // 0.25 суток * 0.1 = 0.025 за шаг: до 1.0 доходит примерно за 40 шагов.
  REQUIRE(first_matured_step >= 0);
  REQUIRE(first_matured_step <= 50);
  REQUIRE(matured_count == 1);
  REQUIRE(crop.mature);
  REQUIRE(crop.growth == 1.0f);
  REQUIRE_FALSE(crop.dead);

  // Созревшая культура не растёт и повторно не «созревает».
  const nd::CropTickResult after = nd::tick_crop(crop, ideal, 10.0f);
  REQUIRE_FALSE(after.matured);
  REQUIRE(after.growth_delta == 0.0f);
  REQUIRE(crop.mature);
  REQUIRE(crop.growth == 1.0f);
}

TEST_CASE("sim_food: harvest happens once and resets the plot", "[sim_food][crop]") {
  nd::CropClimate ideal;
  nd::CropParams params;

  // Сбор с незрелой грядки — 0 и без изменений.
  nd::CropState crop;
  REQUIRE(nd::plant_crop(crop, 3));
  grow_ideal(crop, 2.0f);
  REQUIRE_FALSE(crop.mature);
  REQUIRE(nd::harvest_crop(crop) == 0);
  REQUIRE(crop.planted());
  REQUIRE(crop.growth > 0.0f);

  // Созрела — урожай ровно один раз.
  grow_ideal(crop, 20.0f);
  REQUIRE(crop.mature);
  REQUIRE(nd::harvest_crop(crop) == params.harvest_amount);
  REQUIRE(params.harvest_amount == 3);
  REQUIRE_FALSE(crop.mature);
  REQUIRE_FALSE(crop.dead);
  REQUIRE(crop.growth == 0.0f);
  REQUIRE_FALSE(crop.planted());
  REQUIRE(crop.planted_tick == 0);

  // Повторный сбор без посева — 0.
  REQUIRE(nd::harvest_crop(crop) == 0);
  // И пустая грядка не растёт, пока её не посеяли заново.
  REQUIRE(nd::tick_crop(crop, ideal, 100.0f).growth_delta == 0.0f);

  // Повторный посев даёт второй урожай.
  REQUIRE(nd::plant_crop(crop, 500));
  REQUIRE(nd::tick_crop(crop, ideal, 20.0f).matured);
  REQUIRE(nd::harvest_crop(crop) == 3);

  // Урожай берётся из параметров культуры.
  nd::CropParams rich;
  rich.harvest_amount = 7;
  nd::CropState second;
  REQUIRE(nd::plant_crop(second, 600));
  grow_ideal(second, 20.0f);
  REQUIRE(second.mature);
  REQUIRE(nd::harvest_crop(second, rich) == 7);
  REQUIRE_FALSE(second.planted());

  // Мёртвая грядка урожая не даёт.
  nd::CropState frozen;
  REQUIRE(nd::plant_crop(frozen, 700));
  grow_ideal(frozen, 20.0f);
  nd::CropClimate cold;
  cold.temp_dk = 2700.0f; // -3.2 °C
  REQUIRE(nd::tick_crop(frozen, cold, 1.0f).died);
  REQUIRE(nd::harvest_crop(frozen) == 0);
}

TEST_CASE("sim_food: frost and drought kill by thresholds", "[sim_food][crop]") {
  nd::CropClimate ideal;
  nd::CropClimate cold = ideal;
  cold.temp_dk = 2732.0f; // 0.0 °C — порог включительно
  nd::CropClimate drought = ideal;
  drought.water = 0.1f; // ниже water_min = 0.2

  // Мороз убивает растущую культуру целиком.
  nd::CropState crop;
  REQUIRE(nd::plant_crop(crop, 11));
  REQUIRE(close_to(nd::tick_crop(crop, ideal, 5.0f).growth_delta, 0.5f, 1e-6f));
  const nd::CropTickResult frozen = nd::tick_crop(crop, cold, 1.0f);
  REQUIRE(frozen.died);
  REQUIRE(close_to(frozen.growth_delta, -0.5f, 1e-6f));
  REQUIRE(crop.dead);
  REQUIRE(crop.growth == 0.0f);
  REQUIRE_FALSE(crop.mature);
  // Мёртвая культура не оживает и не растёт.
  REQUIRE(nd::tick_crop(crop, ideal, 100.0f).growth_delta == 0.0f);
  REQUIRE(crop.dead);

  // Чуть выше порога мороза культура растёт как обычно.
  nd::CropState warm;
  REQUIRE(nd::plant_crop(warm, 12));
  nd::CropClimate above = ideal;
  above.temp_dk = static_cast<float>(nd::kRoomTemperatureDk);
  REQUIRE(close_to(nd::tick_crop(warm, above, 1.0f).growth_delta, 0.1f, 1e-6f));
  REQUIRE_FALSE(warm.dead);

  // Засуха отнимает growth за сутки и убивает, когда рост кончился.
  nd::CropState dry;
  REQUIRE(nd::plant_crop(dry, 13));
  REQUIRE(close_to(nd::tick_crop(dry, ideal, 5.0f).growth_delta, 0.5f, 1e-6f));
  const nd::CropTickResult hurt = nd::tick_crop(dry, drought, 1.0f);
  REQUIRE_FALSE(hurt.died);
  REQUIRE(close_to(hurt.growth_delta, -0.25f, 1e-6f));
  REQUIRE(close_to(dry.growth, 0.25f, 1e-6f));
  REQUIRE_FALSE(dry.dead);

  const nd::CropTickResult killed = nd::tick_crop(dry, drought, 1.0f);
  REQUIRE(killed.died);
  REQUIRE(dry.dead);
  REQUIRE(dry.growth == 0.0f);
  REQUIRE(nd::harvest_crop(dry) == 0);

  // Созревшую культуру засуха не убивает: её убирают.
  nd::CropState ripe;
  REQUIRE(nd::plant_crop(ripe, 14));
  grow_ideal(ripe, 20.0f);
  REQUIRE(ripe.mature);
  const nd::CropTickResult wait = nd::tick_crop(ripe, drought, 10.0f);
  REQUIRE_FALSE(wait.died);
  REQUIRE(wait.growth_delta == 0.0f);
  REQUIRE(ripe.mature);
  REQUIRE(nd::harvest_crop(ripe) == 3);

  // Бесплодная почва останавливает рост, но не убивает.
  nd::CropState barren;
  REQUIRE(nd::plant_crop(barren, 15));
  nd::CropClimate poor = ideal;
  poor.soil = 0.1f;
  REQUIRE(nd::tick_crop(barren, poor, 10.0f).growth_delta == 0.0f);
  REQUIRE(barren.growth == 0.0f);
  REQUIRE_FALSE(barren.dead);
}

TEST_CASE("sim_food: crop tick is a deterministic no-op on bad input", "[sim_food][crop]") {
  nd::CropClimate ideal;
  nd::CropState crop;
  REQUIRE(nd::plant_crop(crop, 21));
  grow_ideal(crop, 2.0f);
  const float base = crop.growth;
  REQUIRE(base > 0.0f);

  // Нулевой, отрицательный и NaN шаг ничего не меняют.
  REQUIRE(nd::tick_crop(crop, ideal, 0.0f).growth_delta == 0.0f);
  REQUIRE(nd::tick_crop(crop, ideal, -5.0f).growth_delta == 0.0f);
  REQUIRE(nd::tick_crop(crop, ideal, nan_value()).growth_delta == 0.0f);
  REQUIRE(crop.growth == base);

  // Мусорная погода не протекает в состояние: NaN — это остановка роста.
  nd::CropClimate broken = ideal;
  broken.weather_growth_mult = nan_value();
  REQUIRE(nd::tick_crop(crop, broken, 1.0f).growth_delta == 0.0f);
  REQUIRE(crop.growth == base);

  // Мусорные параметры не разгоняют рост.
  nd::CropParams odd;
  odd.growth_per_day = nan_value();
  REQUIRE(nd::tick_crop(crop, ideal, 1.0f, odd).growth_delta == 0.0f);
  REQUIRE(crop.growth == base);

  // Засуха с нулевым уроном не убивает и не двигает growth.
  nd::CropParams gentle;
  gentle.drought_damage = 0.0f;
  nd::CropClimate drought = ideal;
  drought.water = 0.0f;
  REQUIRE(nd::tick_crop(crop, drought, 1.0f, gentle).growth_delta == 0.0f);
  REQUIRE(crop.growth == base);
  REQUIRE_FALSE(crop.dead);
}

TEST_CASE("sim_food: 1000 crop plots tick within 1 ms (debug)", "[sim_food][crop][perf]") {
  constexpr std::size_t kPlots = 1000;
  constexpr std::size_t kTicks = 200;
  constexpr double kBudgetMsPerTick = 1.0;
  constexpr float kDaysPerTick = 0.2f;

  std::vector<nd::CropState> crops(kPlots);
  for (std::size_t i = 0; i < kPlots; ++i) {
    nd::plant_crop(crops[i], static_cast<std::uint32_t>(i + 1));
  }

  const nd::CropParams params;
  std::vector<double> samples(kTicks);
  std::uint32_t harvested = 0;

  for (std::size_t tick = 0; tick < kTicks; ++tick) {
    nd::CropClimate climate;
    // Влажные и чуть более сухие дни, но без засухи: роста и сбора хватает
    // на весь бюджетный цикл, а гибель проверяется отдельным шагом ниже.
    climate.water = (tick % 5 == 0) ? 0.6f : 0.9f;
    climate.weather_growth_mult = (tick % 3 == 0) ? 0.5f : 1.0f;

    const auto start = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < kPlots; ++i) {
      if (crops[i].mature) {
        harvested += nd::harvest_crop(crops[i], params);
        nd::plant_crop(crops[i], static_cast<std::uint32_t>(tick + 1));
      } else {
        nd::tick_crop(crops[i], climate, kDaysPerTick, params);
      }
    }
    const auto end = std::chrono::steady_clock::now();
    samples[tick] = std::chrono::duration<double, std::milli>(end - start).count();
  }

  // Результат наблюдаем, иначе оптимизатор вправе выкинуть цикл.
  REQUIRE(harvested > 0);

  // Ветка гибели тоже стоит денег: одна засушливая «сутка» убивает незрелые
  // грядки, созревшие остаются ждать сбора.
  nd::CropClimate lethal;
  lethal.water = 0.0f;
  for (nd::CropState& crop : crops) {
    nd::tick_crop(crop, lethal, 100.0f, params);
    REQUIRE(crop.growth >= 0.0f);
    REQUIRE(crop.growth <= 1.0f);
  }
  const auto dead_count = std::count_if(crops.begin(), crops.end(),
                                        [](const nd::CropState& crop) { return crop.dead; });
  REQUIRE(dead_count > 0);

  std::sort(samples.begin(), samples.end());
  const std::size_t p95_index = (kTicks * 95u) / 100u;
  const double p95 = samples[p95_index];
  std::printf("sim_food crop perf: p95=%.3f ms/tick, median=%.3f ms/tick (%zu plots)\n", p95,
              samples[kTicks / 2], kPlots);
  REQUIRE(p95 < kBudgetMsPerTick);
}

TEST_CASE("sim_food: crop profiles distinguish Grain and Vegetable", "[sim_food][crop]") {
  const nd::CropProfile grain = nd::crop_profile(nd::CropKind::Grain);
  REQUIRE(grain.kind == nd::CropKind::Grain);
  REQUIRE(close_to(grain.growth_per_day, 0.35f, 1e-6f));
  REQUIRE(grain.harvest_amount == 3);
  REQUIRE(close_to(grain.shelf_life_days, 180.0f, 1e-6f));
  REQUIRE(grain.bucket == nd::FoodBucket::Stored);

  const nd::CropProfile vegetable = nd::crop_profile(nd::CropKind::Vegetable);
  REQUIRE(vegetable.kind == nd::CropKind::Vegetable);
  REQUIRE(close_to(vegetable.growth_per_day, 0.50f, 1e-6f));
  REQUIRE(vegetable.harvest_amount == 3);
  REQUIRE(close_to(vegetable.shelf_life_days, 14.0f, 1e-6f));
  REQUIRE(vegetable.bucket == nd::FoodBucket::Fresh);
  REQUIRE(vegetable.growth_per_day > grain.growth_per_day);
  REQUIRE(vegetable.shelf_life_days < grain.shelf_life_days);

  // Неизвестный/битый kind -> Grain.
  const nd::CropProfile unknown = nd::crop_profile(static_cast<nd::CropKind>(99));
  REQUIRE(unknown.kind == nd::CropKind::Grain);
  REQUIRE(unknown.bucket == nd::FoodBucket::Stored);
  REQUIRE(close_to(unknown.growth_per_day, 0.35f, 1e-6f));
  REQUIRE(close_to(unknown.shelf_life_days, 180.0f, 1e-6f));
  REQUIRE(nd::normalize_crop_kind(static_cast<nd::CropKind>(255)) == nd::CropKind::Grain);

  // CropParams из профиля: рост и урожай; harvest_crop отдаёт ровно harvest_amount один раз.
  const nd::CropParams params = nd::crop_params(nd::CropKind::Vegetable);
  REQUIRE(close_to(params.growth_per_day, 0.50f, 1e-6f));
  REQUIRE(params.harvest_amount == 3);
  nd::CropState state;
  REQUIRE(nd::plant_crop(state, 10));
  nd::CropClimate ideal;
  nd::tick_crop(state, ideal, 1.0f, params);
  REQUIRE_FALSE(state.mature);
  nd::tick_crop(state, ideal, 5.0f, params);
  REQUIRE(state.mature);
  REQUIRE(nd::harvest_crop(state, params) == 3);
  REQUIRE(nd::harvest_crop(state, params) == 0);
}
