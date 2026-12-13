// tests/sim/food/test_food.cpp — тесты M5-FOOD-01 (зона tests/sim/food/**).
//
// Покрытие:
//   * FoodStock: add/take, слияние позиций, зажим переполнения, отсутствие
//     отрицательного количества, стабильный порядок по DefId, ёмкость;
//   * выбор блюда по порядку каталога среди доступных на складе;
//   * приём пищи: блюдо и место списываются сразу, Hunger восстанавливается
//     только по истечении eat_seconds и зажимается в 0..100;
//   * определённое поведение при пустом складе и полной столовой.

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "food.hpp"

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

nd::Meal make_meal(nd::DefId item, float nutrition, float eat_seconds) {
  nd::Meal meal;
  meal.item = item;
  meal.nutrition = nutrition;
  meal.eat_seconds = eat_seconds;
  return meal;
}

} // namespace

TEST_CASE("sim_food: stock add/take never goes negative", "[sim_food]") {
  nd::FoodStock stock;
  REQUIRE(stock.empty());
  REQUIRE(stock.total() == 0);

  REQUIRE(stock.add(10, 5) == 5);
  REQUIRE(stock.add(10, 3) == 3);
  REQUIRE(stock.count_of(10) == 8);
  REQUIRE(stock.has(10));
  REQUIRE(stock.total() == 8);

  // Берём больше, чем есть: возвращается только реальное количество.
  REQUIRE(stock.take(10, 100) == 8);
  REQUIRE(stock.count_of(10) == 0);
  REQUIRE_FALSE(stock.has(10));
  REQUIRE(stock.empty());

  // Повторный забор из пустой позиции и невалидные аргументы — ноль.
  REQUIRE(stock.take(10, 1) == 0);
  REQUIRE(stock.take(nd::kInvalidDef, 1) == 0);
  REQUIRE(stock.add(nd::kInvalidDef, 5) == 0);
  REQUIRE(stock.add(11, 0) == 0);
  REQUIRE(stock.empty());

  // Переполнение uint32 зажимается, а не переполняется.
  REQUIRE(stock.add(20, std::numeric_limits<std::uint32_t>::max()) ==
          std::numeric_limits<std::uint32_t>::max());
  REQUIRE(stock.add(20, 10) == 0);
  REQUIRE(stock.count_of(20) == std::numeric_limits<std::uint32_t>::max());
}

TEST_CASE("sim_food: stock keeps stable DefId order and bounded capacity", "[sim_food]") {
  nd::FoodStock stock;
  REQUIRE(stock.add(5, 1) == 1);
  REQUIRE(stock.add(3, 1) == 1);
  REQUIRE(stock.add(1, 1) == 1);

  const std::span<const nd::FoodStack> stacks = stock.stacks();
  REQUIRE(stacks.size() == 3);
  REQUIRE(stacks[0].item == 1);
  REQUIRE(stacks[1].item == 3);
  REQUIRE(stacks[2].item == 5);

  REQUIRE(stock.take(3, 1) == 1);
  REQUIRE(stock.stack_count() == 2);
  REQUIRE(stock.stacks()[1].item == 5);

  nd::FoodStock full;
  for (std::size_t i = 0; i < nd::FoodStock::capacity(); ++i) {
    REQUIRE(full.add(static_cast<nd::DefId>(i + 1), 1) == 1);
  }
  REQUIRE(full.stack_count() == nd::FoodStock::capacity());
  // Новый предмет сверх ёмкости не добавляется; существующий — можно.
  REQUIRE(full.add(static_cast<nd::DefId>(nd::FoodStock::capacity() + 1), 1) == 0);
  REQUIRE(full.add(1, 4) == 4);
  REQUIRE(full.count_of(1) == 5);
}

TEST_CASE("sim_food: choose_meal follows menu order among available meals", "[sim_food]") {
  const std::array<nd::Meal, 3> meals{{
      make_meal(1, 20.0f, 1.0f),
      make_meal(2, 50.0f, 2.0f),
      make_meal(3, 35.0f, 1.5f),
  }};

  nd::FoodStock stock;
  // Пустой склад — блюда нет.
  REQUIRE(nd::choose_meal(10.0f, stock, meals) == nullptr);

  stock.add(3, 1);
  REQUIRE(nd::choose_meal(10.0f, stock, meals) == &meals[2]);

  stock.add(1, 1);
  REQUIRE(nd::choose_meal(10.0f, stock, meals) == &meals[0]);

  stock.add(2, 1);
  REQUIRE(nd::choose_meal(10.0f, stock, meals) == &meals[0]);

  // Сытый житель не выбирает блюдо, даже если склад полон.
  REQUIRE(nd::choose_meal(100.0f, stock, meals) == nullptr);
  REQUIRE(nd::choose_meal(255.0f, stock, meals) == nullptr);

  // Негодные записи каталога пропускаются.
  const std::array<nd::Meal, 2> invalid{{
      make_meal(nd::kInvalidDef, 20.0f, 1.0f),
      make_meal(2, 0.0f, 1.0f),
  }};
  REQUIRE(nd::choose_meal(10.0f, stock, invalid) == nullptr);
}

TEST_CASE("sim_food: eating takes time and restores hunger once", "[sim_food]") {
  nd::Needs needs;
  needs.hunger = 0;

  nd::FoodStock stock;
  REQUIRE(stock.add(7, 1) == 1);

  nd::DiningHall hall(1);
  const nd::Meal meal = make_meal(7, 40.0f, 2.0f);

  nd::MealInProgress eating;
  REQUIRE(nd::begin_meal(eating, meal, stock, hall));
  REQUIRE(eating.active());
  REQUIRE(stock.count_of(7) == 0);
  REQUIRE(hall.occupied() == 1);

  // Пока eat_seconds не набрано, голод не меняется.
  REQUIRE(nd::eat(eating, needs, hall, 1.0f) == 0.0f);
  REQUIRE(nd::hunger_value(needs) == 0.0f);
  REQUIRE(nd::eat(eating, needs, hall, 0.5f) == 0.0f);
  REQUIRE(nd::hunger_value(needs) == 0.0f);

  const float restored = nd::eat(eating, needs, hall, 0.5f);
  REQUIRE(restored > 39.0f);
  REQUIRE(restored <= 40.5f);
  REQUIRE(close_to(nd::hunger_value(needs), 40.0f, 1.0f));
  REQUIRE_FALSE(eating.active());
  REQUIRE(hall.occupied() == 0);

  // Блюдо уже съедено — повторно начать нельзя.
  REQUIRE_FALSE(nd::begin_meal(eating, meal, stock, hall));
  REQUIRE(hall.occupied() == 0);
}

TEST_CASE("sim_food: hunger restore clamps at full", "[sim_food]") {
  nd::Needs needs; // hunger = 255 (full)
  nd::FoodStock stock;
  REQUIRE(stock.add(1, 1) == 1);
  nd::DiningHall hall(1);
  const nd::Meal meal = make_meal(1, 100.0f, 1.0f);

  nd::MealInProgress eating;
  REQUIRE(nd::begin_meal(eating, meal, stock, hall));
  const float restored = nd::eat(eating, needs, hall, 1.0f);
  REQUIRE(restored == 0.0f);
  REQUIRE(needs.hunger == 255);
  REQUIRE(hall.occupied() == 0);
}

TEST_CASE("sim_food: empty stock and full hall are defined", "[sim_food]") {
  const nd::Meal meal = make_meal(1, 10.0f, 1.0f);

  // Пустой склад: приём не начинается, место не занимается.
  nd::FoodStock empty_stock;
  nd::DiningHall hall(4);
  nd::MealInProgress blocked;
  REQUIRE_FALSE(nd::begin_meal(blocked, meal, empty_stock, hall));
  REQUIRE(hall.occupied() == 0);
  REQUIRE_FALSE(blocked.active());

  // Полная столовая: блюдо не списывается.
  nd::FoodStock stock;
  REQUIRE(stock.add(1, 2) == 2);
  nd::DiningHall single(1);
  nd::MealInProgress first;
  nd::MealInProgress second;
  REQUIRE(nd::begin_meal(first, meal, stock, single));
  REQUIRE(stock.count_of(1) == 1);
  REQUIRE(single.full());
  REQUIRE_FALSE(nd::begin_meal(second, meal, stock, single));
  REQUIRE(stock.count_of(1) == 1);
  REQUIRE(single.occupied() == 1);

  // После завершения первого место освобождается и второй может поесть.
  nd::Needs needs;
  needs.hunger = 0;
  REQUIRE(nd::eat(first, needs, single, 1.0f) > 0.0f);
  REQUIRE(single.occupied() == 0);
  REQUIRE(nd::begin_meal(second, meal, stock, single));
  REQUIRE(stock.count_of(1) == 0);

  // Столовая без мест всегда занята.
  nd::DiningHall none(0);
  REQUIRE(none.full());
  REQUIRE_FALSE(none.take_seat());
  REQUIRE_FALSE(none.free_seat());
}

TEST_CASE("sim_food: begin_meal convenience picks from catalog", "[sim_food]") {
  nd::FoodStock stock;
  REQUIRE(stock.add(2, 1) == 1);
  const std::array<nd::Meal, 2> meals{{
      make_meal(1, 20.0f, 1.0f),
      make_meal(2, 30.0f, 1.0f),
  }};
  nd::DiningHall hall(1);
  nd::MealInProgress eating;

  REQUIRE(nd::begin_meal(eating, 10.0f, stock, hall, meals));
  REQUIRE(eating.item == 2);
  REQUIRE(stock.count_of(2) == 0);

  // Сытый житель ничего не начинает.
  nd::MealInProgress full;
  REQUIRE_FALSE(nd::begin_meal(full, 100.0f, stock, hall, meals));
}
