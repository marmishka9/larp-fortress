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

TEST_CASE("sim_food: harvest EMA alpha 0.25 and warmup gate (M47)", "[sim_food]") {
  nd::EmaState ema;
  REQUIRE_FALSE(ema.warmed_up());
  const double first = ema.sample(100.0, 0.25);
  REQUIRE((first > 24.99 && first < 25.01));
  REQUIRE(ema.samples == 1);
  REQUIRE_FALSE(ema.warmed_up());
  const double second = ema.sample(0.0, 0.25);
  REQUIRE((second > 18.74 && second < 18.76));
  REQUIRE_FALSE(ema.warmed_up());
  const double third = ema.sample(0.0, 0.25);
  REQUIRE((third > 14.04 && third < 14.08));
  REQUIRE(ema.warmed_up()); // 3 отсчёта — прогрев завершён
  const double fourth = ema.sample(0.0, 0.25);
  REQUIRE((fourth > 10.53 && fourth < 10.57));
  REQUIRE(ema.samples == 4);

  // alpha санитизируется в (0, 1].
  const double alpha = nd::sanitize_ema_alpha(0.25);
  REQUIRE((alpha > 0.0 && alpha <= 1.0));
  const double zero_alpha = nd::sanitize_ema_alpha(0.0);
  REQUIRE((zero_alpha > 0.0 && zero_alpha <= 1.0));
  const double negative_alpha = nd::sanitize_ema_alpha(-1.0);
  REQUIRE((negative_alpha > 0.0 && negative_alpha <= 1.0));
  const double nan_alpha = nd::sanitize_ema_alpha(std::numeric_limits<double>::quiet_NaN());
  REQUIRE((nan_alpha > 0.0 && nan_alpha <= 1.0));
  const double inf_alpha = nd::sanitize_ema_alpha(std::numeric_limits<double>::infinity());
  REQUIRE((inf_alpha > 0.0 && inf_alpha <= 1.0));
  REQUIRE(nd::sanitize_ema_alpha(2.5) == 1.0);
  REQUIRE(nd::ema_next(0.0, 100.0, 1.0) == 100.0);

  // Гейт миграции закрыт, пока отсчётов меньше 3.
  nd::EmaState gate;
  REQUIRE_FALSE(gate.warmed_up());
  gate.sample(50.0);
  REQUIRE_FALSE(gate.warmed_up());
  gate.sample(40.0);
  REQUIRE_FALSE(gate.warmed_up());
  gate.sample(30.0);
  REQUIRE(gate.warmed_up());
  gate.reset();
  REQUIRE_FALSE(gate.warmed_up());
  REQUIRE(gate.value == 0.0);
  REQUIRE(gate.samples == 0);
}

TEST_CASE("sim_food: food and water need/reserve formulas (M47)", "[sim_food]") {
  REQUIRE(nd::food_need_units(50, 2, 6) == 58);
  REQUIRE(nd::water_need_units(50) == 50);
  REQUIRE(nd::food_reserve_units(50) == 100);
  REQUIRE(nd::water_reserve_units(50) == 50);

  // ceil для дробных долей и порчи: 50 + 2 + 6 + ceil(1.2) = 60.
  REQUIRE(nd::food_need_units(50, 2, 6, 1.2) == 60);
  // Дробная норма жителя округляется вверх: ceil(50 * 0.714) = 36.
  REQUIRE(nd::water_need_units(50, 0.889) == 45);
  REQUIRE(nd::food_need_units(50, 0, 0, 0.0, 0.714) == 36);

  // Мусор/отрицательные значения не ломают формулы.
  REQUIRE(nd::food_need_units(-5, -2, -3) == 0);
  REQUIRE(nd::food_need_units(10, 0, 0, std::numeric_limits<double>::quiet_NaN()) == 10);
  REQUIRE(nd::food_need_units(10, 0, 0, 0.0, std::numeric_limits<double>::infinity()) == 0);
  REQUIRE(nd::water_need_units(0) == 0);
  REQUIRE(nd::water_need_units(-10) == 0);
  REQUIRE(nd::water_need_units(10, std::numeric_limits<double>::quiet_NaN()) == 0);
  REQUIRE(nd::food_reserve_units(-1) == 0);
  REQUIRE(nd::food_reserve_units(50, 2) == 100);
  REQUIRE(nd::water_reserve_units(50, 1) == 50);
  REQUIRE(nd::water_reserve_units(-3) == 0);

  // Средняя дробная порча ведер: 1/14 свежего + 1/180 хранимого.
  const double spoil = nd::spoil_per_day_units(100, 900);
  REQUIRE((spoil > 12.13 && spoil < 12.16)); // 100/14 + 900/180 = 7.142857 + 5
  REQUIRE(nd::spoil_per_day_units(0, 0) == 0.0);
  REQUIRE(nd::spoil_per_day_units(-5, -10) == 0.0);
}
