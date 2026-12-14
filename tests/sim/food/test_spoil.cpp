// tests/sim/food/test_spoil.cpp — тесты M43-FOOD-03 (зона tests/sim/food/**).
//
// Покрытие:
//   * preserve_factor: свежее 1.0, сушёное 0.25, консервы 0.1, мусор — свежее;
//   * spoil_amount: floor(count * доля), зажим на 0 и count, большие числа без
//     потери точности;
//   * spoil_food: каждая позиция уменьшается, опустевшие удаляются, порядок
//     DefId сохраняется, ratio <= 0/NaN — no-op;
//   * spoil_day: консервация замедляет порчу, колбэк по DefId даёт разным
//     позициям разные доли, nullptr-колбэк = свежее;
//   * детерминизм: два одинаковых склада портятся одинаково.

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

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

// Тестовый «реестр»: класс консервации по DefId, контекст — таблица.
struct PreserveTable {
  std::array<nd::Preservation, 8> by_id{};
  std::size_t size = 0;
};

nd::Preservation lookup_preservation(nd::DefId item, const void* context) {
  const auto* table = static_cast<const PreserveTable*>(context);
  if (table == nullptr || item == nd::kInvalidDef || item > table->size) {
    return nd::Preservation::Fresh;
  }
  return table->by_id[item - 1];
}

} // namespace

TEST_CASE("sim_food: preserve_factor slows spoilage by class", "[sim_food]") {
  REQUIRE(nd::preserve_factor(nd::Preservation::Fresh) == 1.0f);
  REQUIRE(close_to(nd::preserve_factor(nd::Preservation::Dried), 0.25f, 1.0e-6f));
  REQUIRE(close_to(nd::preserve_factor(nd::Preservation::Canned), 0.1f, 1.0e-6f));

  // Консервация только замедляет: множитель в (0, 1).
  REQUIRE(nd::preserve_factor(nd::Preservation::Dried) <
          nd::preserve_factor(nd::Preservation::Fresh));
  REQUIRE(nd::preserve_factor(nd::Preservation::Canned) <
          nd::preserve_factor(nd::Preservation::Dried));
  REQUIRE(nd::preserve_factor(nd::Preservation::Canned) > 0.0f);

  // Мусорное значение не «консервирует» еду бесплатно.
  const auto bogus = static_cast<nd::Preservation>(200);
  REQUIRE(nd::preserve_factor(bogus) == 1.0f);
  REQUIRE(nd::preserve_factor(nd::Preservation::Count) == 1.0f);
}

TEST_CASE("sim_food: spoil_amount floors and clamps", "[sim_food]") {
  REQUIRE(nd::spoil_amount(10, 0.5f) == 5);
  REQUIRE(nd::spoil_amount(7, 0.5f) == 3);  // 3.5 -> 3
  REQUIRE(nd::spoil_amount(9, 0.3f) == 2);  // 2.7 -> 2
  REQUIRE(nd::spoil_amount(1, 0.25f) == 0); // доля штуки не портится
  REQUIRE(nd::spoil_amount(4, 0.25f) == 1);
  REQUIRE(nd::spoil_amount(0, 0.5f) == 0);

  // Зажим сверху: доля >= 1 съедает позицию целиком.
  REQUIRE(nd::spoil_amount(8, 1.0f) == 8);
  REQUIRE(nd::spoil_amount(8, 2.0f) == 8);
  REQUIRE(nd::spoil_amount(std::numeric_limits<std::uint32_t>::max(), 1.0f) ==
          std::numeric_limits<std::uint32_t>::max());

  // Мусор и ноль — no-op.
  REQUIRE(nd::spoil_amount(8, 0.0f) == 0);
  REQUIRE(nd::spoil_amount(8, -0.5f) == 0);
  REQUIRE(nd::spoil_amount(8, std::numeric_limits<float>::quiet_NaN()) == 0);
  REQUIRE(nd::spoil_amount(8, std::numeric_limits<float>::infinity()) == 0);

  // Большие количества считаются в double: floor(UINT32_MAX * 0.5) точный.
  REQUIRE(nd::spoil_amount(std::numeric_limits<std::uint32_t>::max(), 0.5f) ==
          std::numeric_limits<std::uint32_t>::max() / 2);
}

TEST_CASE("sim_food: spoil_food removes the daily share of every stack", "[sim_food]") {
  nd::FoodStock stock;
  REQUIRE(stock.add(2, 10) == 10); // 10 * 0.5 = 5 -> останется 5
  REQUIRE(stock.add(1, 2) == 2);   // 2 * 0.5 = 1 -> останется 1
  REQUIRE(stock.add(3, 3) == 3);   // 3 * 0.5 = 1.5 -> 1, останется 2

  REQUIRE(nd::spoil_food(stock, 0.5f) == 7);
  REQUIRE(stock.count_of(1) == 1);
  REQUIRE(stock.count_of(2) == 5);
  REQUIRE(stock.count_of(3) == 2);
  REQUIRE(stock.total() == 8);

  // Порядок по DefId не ломается, позиции не дублируются.
  const std::span<const nd::FoodStack> stacks = stock.stacks();
  REQUIRE(stacks.size() == 3);
  REQUIRE(stacks[0].item == 1);
  REQUIRE(stacks[1].item == 2);
  REQUIRE(stacks[2].item == 3);
}

TEST_CASE("sim_food: spoil_food drops emptied stacks", "[sim_food]") {
  nd::FoodStock stock;
  REQUIRE(stock.add(1, 2) == 2);
  REQUIRE(stock.add(2, 4) == 4);
  REQUIRE(stock.add(3, 1) == 1);

  // ratio 1 съедает всё: склад пуст, позиции удалены, а не обнулены.
  REQUIRE(nd::spoil_food(stock, 1.0f) == 7);
  REQUIRE(stock.empty());
  REQUIRE(stock.stack_count() == 0);
  REQUIRE(stock.total() == 0);

  // Отдельно: опустевшая позиция удаляется и при дневной порче, если базовая
  // доля с множителем дотягивает до 1 (здесь 10 * 1.0 -> зажим в count).
  nd::FoodStock partial;
  REQUIRE(partial.add(5, 4) == 4);
  REQUIRE(partial.add(6, 100) == 100);
  REQUIRE(nd::spoil_day(partial, 10.0f, nd::Preservation::Fresh) == 104);
  REQUIRE_FALSE(partial.has(5));
  REQUIRE_FALSE(partial.has(6));
  REQUIRE(partial.empty());
}

TEST_CASE("sim_food: partial spoilage never empties a stack", "[sim_food]") {
  // floor(count * ratio) < count для 0 < ratio < 1, поэтому при неполной доле
  // позиция только уменьшается: последняя штука не «испаряется» половиной.
  nd::FoodStock stock;
  REQUIRE(stock.add(1, 1) == 1);
  REQUIRE(stock.add(2, 3) == 3);
  REQUIRE(nd::spoil_food(stock, 0.9f) == 2); // 0 и 2
  REQUIRE(stock.count_of(1) == 1);
  REQUIRE(stock.count_of(2) == 1);
  REQUIRE(stock.stack_count() == 2);
}

TEST_CASE("sim_food: spoil_food ignores zero, negative and NaN ratio", "[sim_food]") {
  nd::FoodStock stock;
  REQUIRE(stock.add(1, 10) == 10);
  REQUIRE(stock.add(2, 3) == 3);

  REQUIRE(nd::spoil_food(stock, 0.0f) == 0);
  REQUIRE(nd::spoil_food(stock, -1.0f) == 0);
  REQUIRE(nd::spoil_food(stock, std::numeric_limits<float>::quiet_NaN()) == 0);
  REQUIRE(stock.total() == 13);
  REQUIRE(stock.stack_count() == 2);

  // ratio > 1 не уводит склад в минус.
  REQUIRE(nd::spoil_food(stock, 3.0f) == 13);
  REQUIRE(stock.empty());

  // Пустой склад — ноль без побочных эффектов.
  REQUIRE(nd::spoil_food(stock, 0.5f) == 0);
  REQUIRE(stock.empty());
}

TEST_CASE("sim_food: spoil_day applies preservation", "[sim_food]") {
  const auto fill = [](nd::FoodStock& stock) {
    stock.add(1, 100);
    stock.add(2, 100);
    stock.add(3, 100);
  };

  nd::FoodStock fresh;
  fill(fresh);
  REQUIRE(nd::spoil_day(fresh, 0.5f, nd::Preservation::Fresh) == 150);
  REQUIRE(fresh.count_of(1) == 50);

  nd::FoodStock dried;
  fill(dried);
  // 100 * 0.5 * 0.25 = 12.5 -> 12 с каждой позиции.
  REQUIRE(nd::spoil_day(dried, 0.5f, nd::Preservation::Dried) == 36);
  REQUIRE(dried.count_of(1) == 88);

  nd::FoodStock canned;
  fill(canned);
  // 100 * 0.5 * 0.1 = 5.
  REQUIRE(nd::spoil_day(canned, 0.5f, nd::Preservation::Canned) == 15);
  REQUIRE(canned.count_of(1) == 95);

  // Консервы сохраняют больше сушёного, сушёное — больше свежего.
  REQUIRE(canned.total() > dried.total());
  REQUIRE(dried.total() > fresh.total());
}

TEST_CASE("sim_food: spoil_day uses per-item lookup", "[sim_food]") {
  nd::FoodStock stock;
  REQUIRE(stock.add(1, 100) == 100); // пеммикан
  REQUIRE(stock.add(2, 100) == 100); // свежее мясо
  REQUIRE(stock.add(3, 100) == 100); // консервы

  PreserveTable table;
  table.by_id[0] = nd::Preservation::Dried;
  table.by_id[1] = nd::Preservation::Fresh;
  table.by_id[2] = nd::Preservation::Canned;
  table.size = 3;

  // 100*0.5*0.25=12, 100*0.5*1.0=50, 100*0.5*0.1=5.
  REQUIRE(nd::spoil_day(stock, 0.5f, &lookup_preservation, &table) == 67);
  REQUIRE(stock.count_of(1) == 88);
  REQUIRE(stock.count_of(2) == 50);
  REQUIRE(stock.count_of(3) == 95);

  // nullptr-колбэк — все позиции считаются свежими.
  nd::FoodStock plain;
  REQUIRE(plain.add(1, 100) == 100);
  REQUIRE(nd::spoil_day(plain, 0.5f, nullptr, nullptr) == 50);
  REQUIRE(plain.count_of(1) == 50);

  // Нулевая/мусорная базовая доля — no-op даже с колбэком.
  nd::FoodStock untouched;
  REQUIRE(untouched.add(1, 10) == 10);
  REQUIRE(nd::spoil_day(untouched, 0.0f, &lookup_preservation, &table) == 0);
  REQUIRE(nd::spoil_day(untouched, std::numeric_limits<float>::quiet_NaN(), &lookup_preservation,
                        &table) == 0);
  REQUIRE(untouched.count_of(1) == 10);
}

TEST_CASE("sim_food: spoilage is deterministic", "[sim_food]") {
  const auto fill = [](nd::FoodStock& stock) {
    for (nd::DefId item = 1; item <= 20; ++item) {
      stock.add(item, static_cast<std::uint32_t>(item) * 3);
    }
  };

  nd::FoodStock first;
  nd::FoodStock second;
  fill(first);
  fill(second);

  for (int day = 0; day < 5; ++day) {
    REQUIRE(nd::spoil_food(first, 0.2f) == nd::spoil_food(second, 0.2f));
    REQUIRE(first.total() == second.total());
  }
  REQUIRE(first.stack_count() == second.stack_count());
  const std::span<const nd::FoodStack> a = first.stacks();
  const std::span<const nd::FoodStack> b = second.stacks();
  REQUIRE(a.size() == b.size());
  for (std::size_t i = 0; i < a.size(); ++i) {
    REQUIRE(a[i].item == b[i].item);
    REQUIRE(a[i].count == b[i].count);
  }
}
