// tests/sim/food/test_spoil.cpp — тесты M43-FOOD-03 (зона tests/sim/food/**).
//
// Единая модель порчи: срок хранения берётся из FoodDef::spoilage_s (секунды
// при комнатной температуре), консервация отражена в самом сроке в данных
// (мясо ~2 сут, сушёное ~90, пеммикан ~180, консервы ~10 лет), фиксированных
// множителей классов и второго enum в модуле нет.
//
// Покрытие:
//   * spoil_ratio_for_shelf_life: days * 86400 / shelf_life_s, мусор — 0,
//     результат конечен;
//   * spoil_amount: floor(count * доля), зажим на 0 и count, большие числа без
//     потери точности;
//   * spoil_food: каждая позиция уменьшается, опустевшие удаляются, порядок
//     DefId сохраняется, ratio <= 0/NaN — no-op;
//   * spoil_day: срок хранения из данных замедляет сушёное/пеммикан/консервы,
//     колбэк по DefId даёт разным позициям разные доли, nullptr/мусор — no-op;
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

// Сроки хранения из data/items (секунды при комнатной температуре).
constexpr float kDay = nd::kSecondsPerDay;
constexpr float kMeatShelfS = 2.0f * kDay;       // item:meat — 172800
constexpr float kDriedShelfS = 90.0f * kDay;     // item:dried_meat — 7776000
constexpr float kPemmicanShelfS = 180.0f * kDay; // item:pemmican — 15552000
constexpr float kCannedShelfS = 3650.0f * kDay;  // item:food_can — 315360000

// Тестовый «реестр»: срок хранения по DefId, контекст — таблица.
struct ShelfTable {
  std::array<float, 8> by_id{};
  std::size_t size = 0;
};

float lookup_shelf_life(nd::DefId item, const void* context) {
  const auto* table = static_cast<const ShelfTable*>(context);
  if (table == nullptr || item == nd::kInvalidDef || item > table->size) {
    return 0.0f; // нет сведений — не портится
  }
  return table->by_id[item - 1];
}

} // namespace

TEST_CASE("sim_food: spoil ratio derives from shelf life and days", "[sim_food]") {
  REQUIRE(nd::kSecondsPerDay == 86400.0f);

  // Двое суток — за сутки портится половина, за половину суток — четверть.
  REQUIRE(close_to(nd::spoil_ratio_for_shelf_life(kMeatShelfS, 1.0f), 0.5f, 1.0e-6f));
  REQUIRE(close_to(nd::spoil_ratio_for_shelf_life(kMeatShelfS, 0.5f), 0.25f, 1.0e-6f));
  REQUIRE(close_to(nd::spoil_ratio_for_shelf_life(kDriedShelfS, 1.0f), 1.0f / 90.0f, 1.0e-7f));
  REQUIRE(close_to(nd::spoil_ratio_for_shelf_life(kPemmicanShelfS, 1.0f), 1.0f / 180.0f, 1.0e-7f));
  // Консервы (10 лет) за сутки теряют долю ~1/3650.
  REQUIRE(close_to(nd::spoil_ratio_for_shelf_life(kCannedShelfS, 1.0f), 1.0f / 3650.0f, 1.0e-8f));

  // Короткий срок даёт долю > 1, но конечную; spoil_amount зажмёт по count.
  const float very_short = nd::spoil_ratio_for_shelf_life(1.0f, 1.0f);
  REQUIRE(std::isfinite(very_short));
  REQUIRE(close_to(very_short, 86400.0f, 1.0f));
  // Переполнение float на входе не превращается в inf/NaN.
  const float huge_days = nd::spoil_ratio_for_shelf_life(1.0f, std::numeric_limits<float>::max());
  REQUIRE(std::isfinite(huge_days));
  REQUIRE(huge_days > 1.0f);

  // Непортящийся или мусорный срок — доля 0 («не портится», как в items).
  REQUIRE(nd::spoil_ratio_for_shelf_life(0.0f, 1.0f) == 0.0f);
  REQUIRE(nd::spoil_ratio_for_shelf_life(-kDay, 1.0f) == 0.0f);
  REQUIRE(nd::spoil_ratio_for_shelf_life(std::numeric_limits<float>::quiet_NaN(), 1.0f) == 0.0f);
  REQUIRE(nd::spoil_ratio_for_shelf_life(std::numeric_limits<float>::infinity(), 1.0f) == 0.0f);
  REQUIRE(nd::spoil_ratio_for_shelf_life(-std::numeric_limits<float>::infinity(), 1.0f) == 0.0f);

  // Мусорное/нулевое время — доля 0.
  REQUIRE(nd::spoil_ratio_for_shelf_life(kMeatShelfS, 0.0f) == 0.0f);
  REQUIRE(nd::spoil_ratio_for_shelf_life(kMeatShelfS, -1.0f) == 0.0f);
  REQUIRE(nd::spoil_ratio_for_shelf_life(kMeatShelfS, std::numeric_limits<float>::quiet_NaN()) ==
          0.0f);
  REQUIRE(nd::spoil_ratio_for_shelf_life(kMeatShelfS, std::numeric_limits<float>::infinity()) ==
          0.0f);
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

  // Отдельно: опустевшая позиция удаляется и при дневной порче, когда срок
  // хранения короче суток (доля > 1 зажимается в count).
  nd::FoodStock partial;
  REQUIRE(partial.add(5, 4) == 4);
  REQUIRE(partial.add(6, 100) == 100);
  REQUIRE(nd::spoil_day(partial, 1.0f, 3600.0f) == 104); // срок 1 час, сутки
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
  REQUIRE(nd::spoil_food(stock, std::numeric_limits<float>::infinity()) == 0);
  REQUIRE(stock.total() == 13);
  REQUIRE(stock.stack_count() == 2);

  // ratio > 1 не уводит склад в минус.
  REQUIRE(nd::spoil_food(stock, 3.0f) == 13);
  REQUIRE(stock.empty());

  // Пустой склад — ноль без побочных эффектов.
  REQUIRE(nd::spoil_food(stock, 0.5f) == 0);
  REQUIRE(stock.empty());
}

TEST_CASE("sim_food: spoil_day slows preserved food via shelf life", "[sim_food]") {
  const auto fill = [](nd::FoodStock& stock) {
    stock.add(1, 100);
    stock.add(2, 100);
    stock.add(3, 100);
  };

  nd::FoodStock fresh;
  fill(fresh);
  // Свежее (2 сут): 100 * 0.5 = 50 с позиции.
  REQUIRE(nd::spoil_day(fresh, 1.0f, kMeatShelfS) == 150);
  REQUIRE(fresh.count_of(1) == 50);

  nd::FoodStock dried;
  fill(dried);
  // Сушёное (90 сут): 100 * (1/90) = 1.11 -> 1 с позиции.
  REQUIRE(nd::spoil_day(dried, 1.0f, kDriedShelfS) == 3);
  REQUIRE(dried.count_of(1) == 99);

  nd::FoodStock pemmican;
  fill(pemmican);
  // Пеммикан (180 сут): 100 * (1/180) = 0.55 -> 0 с позиции за сутки.
  REQUIRE(nd::spoil_day(pemmican, 1.0f, kPemmicanShelfS) == 0);
  REQUIRE(pemmican.total() == 300);
  // За полсрока (90 суток) портится та же половина, что у свежего за сутки.
  REQUIRE(nd::spoil_day(pemmican, (kPemmicanShelfS / kDay) * 0.5f, kPemmicanShelfS) == 150);
  REQUIRE(pemmican.count_of(1) == 50);

  nd::FoodStock canned;
  fill(canned);
  // Консервы (10 лет): за год 100 * 0.1 = 10 с позиции.
  REQUIRE(nd::spoil_day(canned, 365.0f, kCannedShelfS) == 30);
  REQUIRE(canned.count_of(1) == 90);

  // Консервация только замедляет: canned > dried > fresh на те же сутки.
  nd::FoodStock fresh_day;
  nd::FoodStock dried_day;
  nd::FoodStock canned_day;
  fill(fresh_day);
  fill(dried_day);
  fill(canned_day);
  nd::spoil_day(fresh_day, 1.0f, kMeatShelfS);
  nd::spoil_day(dried_day, 1.0f, kDriedShelfS);
  nd::spoil_day(canned_day, 1.0f, kCannedShelfS);
  REQUIRE(canned_day.total() > dried_day.total());
  REQUIRE(dried_day.total() > fresh_day.total());

  // Нулевое/мусорное время и непортящийся срок — no-op.
  REQUIRE(nd::spoil_day(fresh_day, 0.0f, kMeatShelfS) == 0);
  REQUIRE(nd::spoil_day(fresh_day, -1.0f, kMeatShelfS) == 0);
  REQUIRE(nd::spoil_day(fresh_day, std::numeric_limits<float>::quiet_NaN(), kMeatShelfS) == 0);
  REQUIRE(nd::spoil_day(fresh_day, 1.0f, 0.0f) == 0);
  REQUIRE(nd::spoil_day(fresh_day, 1.0f, std::numeric_limits<float>::quiet_NaN()) == 0);
  REQUIRE(fresh_day.total() == 150);
}

TEST_CASE("sim_food: spoil_day uses per-item shelf-life lookup", "[sim_food]") {
  nd::FoodStock stock;
  REQUIRE(stock.add(1, 100) == 100); // свежее мясо (2 сут)
  REQUIRE(stock.add(2, 100) == 100); // сушёное (90 сут)
  REQUIRE(stock.add(3, 100) == 100); // консервы (10 лет)
  REQUIRE(stock.add(4, 180) == 180); // пеммикан (180 сут) — 180/180 = 1
  REQUIRE(stock.add(5, 100) == 100); // нет сведений — не портится

  ShelfTable table;
  table.by_id[0] = kMeatShelfS;
  table.by_id[1] = kDriedShelfS;
  table.by_id[2] = kCannedShelfS;
  table.by_id[3] = kPemmicanShelfS;
  table.size = 4;

  // 100*0.5=50, 100*(1/90)=1, 100*(1/3650)=0, 180*(1/180)=1, item 5 = 0.
  REQUIRE(nd::spoil_day(stock, 1.0f, &lookup_shelf_life, &table) == 52);
  REQUIRE(stock.count_of(1) == 50);
  REQUIRE(stock.count_of(2) == 99);
  REQUIRE(stock.count_of(3) == 100);
  REQUIRE(stock.count_of(4) == 179);
  REQUIRE(stock.count_of(5) == 100);

  // nullptr-колбэк — сведений нет, склад не меняется.
  nd::FoodStock plain;
  REQUIRE(plain.add(1, 100) == 100);
  REQUIRE(nd::spoil_day(plain, 1.0f, nullptr, nullptr) == 0);
  REQUIRE(plain.count_of(1) == 100);

  // Нулевое/мусорное время — no-op даже с колбэком.
  nd::FoodStock untouched;
  REQUIRE(untouched.add(1, 100) == 100);
  REQUIRE(nd::spoil_day(untouched, 0.0f, &lookup_shelf_life, &table) == 0);
  REQUIRE(nd::spoil_day(untouched, std::numeric_limits<float>::quiet_NaN(), &lookup_shelf_life,
                        &table) == 0);
  REQUIRE(nd::spoil_day(untouched, std::numeric_limits<float>::infinity(), &lookup_shelf_life,
                        &table) == 0);
  REQUIRE(untouched.count_of(1) == 100);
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
