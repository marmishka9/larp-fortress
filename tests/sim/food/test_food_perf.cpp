// tests/sim/food/test_food_perf.cpp — грубый бюджет M5-FOOD-01.
//
// Сценарий: 1000 жителей и 100 блюд. Каждый тик:
//   * житель снова голоден (hunger = 0), чтобы выбор блюда реально выполнялся;
//   * если приём не идёт, выбирается блюдо из каталога и списывается со склада;
//   * eat() завершает приём за один шаг (eat_seconds == dt) и восстанавливает
//     Hunger.
//
// Бюджет 1 мс на тик в Debug — из acceptance задачи. p95, а не среднее:
// разовые промахи не должны маскировать хвост.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <vector>

#include "food.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

TEST_CASE("sim_food: 1000 residents and 100 meals within 1 ms (debug)", "[sim_food][perf]") {
  constexpr std::size_t kResidents = 1000;
  constexpr std::size_t kMeals = 100;
  constexpr std::size_t kTicks = 200;
  constexpr double kBudgetMsPerTick = 1.0;
  constexpr float kEatSeconds = 0.05f;
  constexpr float kDt = kEatSeconds;

  std::vector<nd::Meal> meals(kMeals);
  nd::FoodStock stock;
  for (std::size_t i = 0; i < kMeals; ++i) {
    const nd::DefId item = static_cast<nd::DefId>(i + 1);
    nd::Meal meal;
    meal.item = item;
    meal.nutrition = 10.0f;
    meal.eat_seconds = kEatSeconds;
    meals[i] = meal;
    stock.add(item, 1000000);
  }

  std::vector<nd::Needs> residents(kResidents);
  std::vector<nd::MealInProgress> eating(kResidents);
  nd::DiningHall hall(static_cast<std::uint32_t>(kResidents));
  std::vector<double> samples(kTicks);

  const std::span<const nd::Meal> meal_span(meals);
  std::uint64_t checksum = 0;

  for (std::size_t tick = 0; tick < kTicks; ++tick) {
    const auto start = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < kResidents; ++i) {
      residents[i].hunger = 0; // снова голоден: выбор и еда каждый тик
      if (!eating[i].active()) {
        nd::begin_meal(eating[i], nd::hunger_value(residents[i]), stock, hall, meal_span);
      }
      nd::eat(eating[i], residents[i], hall, kDt);
      checksum += residents[i].hunger;
    }
    const auto end = std::chrono::steady_clock::now();
    samples[tick] = std::chrono::duration<double, std::milli>(end - start).count();
  }

  // Результат наблюдаем, иначе оптимизатор вправе выкинуть цикл.
  REQUIRE(checksum > 0);
  REQUIRE(stock.empty() == false);

  std::sort(samples.begin(), samples.end());
  const std::size_t p95_index = (kTicks * 95u) / 100u;
  const double p95 = samples[p95_index];
  std::printf("sim_food perf: p95=%.3f ms/tick, median=%.3f ms/tick (%zu residents, %zu meals)\n",
              p95, samples[kTicks / 2], kResidents, kMeals);
  REQUIRE(p95 < kBudgetMsPerTick);
}
