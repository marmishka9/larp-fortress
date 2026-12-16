// tests/sim/food/test_spoil.cpp — тесты M43-FOOD-03 (зона tests/sim/food/**).
//
// Единая модель порчи: срок хранения берётся из FoodDef::spoilage_s (секунды
// при комнатной температуре), консервация отражена в самом сроке в данных
// (мясо ~2 сут, сушёное ~90, пеммикан ~180, консервы ~10 лет), фиксированных
// множителей классов и второго enum в модуле нет.
//
// Порча аддитивна по времени: FoodStock хранит в позиции непрерывный остаток
// (double: spoil_remaining/spoil_fresh), поэтому N дневных вызовов
// эквивалентны одному вызову за N суток (в пределах округления), а дробная
// потеря не теряется. `spoil_amount` — stateless floor-хелпер, не накопитель.
//
// Покрытие:
//   * spoil_ratio_for_shelf_life(game_days, shelf_life_s): days * 86400 /
//     shelf_life_s, мусор — 0, результат конечен;
//   * spoil_amount: floor(count * доля), зажим на 0 и count, большие числа без
//     потери точности;
//   * spoil_food: каждая позиция уменьшается, опустевшие удаляются, порядок
//     DefId сохраняется, ratio <= 0/NaN — no-op, дробный остаток копится;
//   * spoil_day: срок хранения из данных замедляет сушёное/пеммикан/консервы,
//     колбэк по DefId даёт разным позициям разные доли, nullptr/мусор — no-op;
//   * аддитивность: 180 дневных вызовов пеммикана == один вызов на 180 сут,
//     3650 дневных вызовов консервов == один вызов на 3650 сут;
//   * take/удаление позиции сбрасывает остаток, копия склада его сохраняет;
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
  if (table == nullptr || table->size == 0 || item < 1 || item > table->size) {
    return 0.0f; // нет сведений — не портится
  }
  return table->by_id[item - 1];
}

} // namespace

TEST_CASE("sim_food: spoil ratio derives from shelf life and days", "[sim_food]") {
  REQUIRE(nd::kSecondsPerDay == 86400.0f);

  // Порядок аргументов: (game_days, shelf_life_s) — как у spoil_day.
  // Двое суток — за сутки портится половина, за половину суток — четверть.
  REQUIRE(close_to(nd::spoil_ratio_for_shelf_life(1.0f, kMeatShelfS), 0.5f, 1.0e-6f));
  REQUIRE(close_to(nd::spoil_ratio_for_shelf_life(0.5f, kMeatShelfS), 0.25f, 1.0e-6f));
  REQUIRE(close_to(nd::spoil_ratio_for_shelf_life(1.0f, kDriedShelfS), 1.0f / 90.0f, 1.0e-7f));
  REQUIRE(close_to(nd::spoil_ratio_for_shelf_life(1.0f, kPemmicanShelfS), 1.0f / 180.0f, 1.0e-7f));
  // Консервы (10 лет) за сутки теряют долю ~1/3650.
  REQUIRE(close_to(nd::spoil_ratio_for_shelf_life(1.0f, kCannedShelfS), 1.0f / 3650.0f, 1.0e-8f));

  // Короткий срок даёт долю > 1, но конечную; доля >= 1 съедает позицию.
  const float very_short = nd::spoil_ratio_for_shelf_life(1.0f, 1.0f);
  REQUIRE(std::isfinite(very_short));
  REQUIRE(close_to(very_short, 86400.0f, 1.0f));
  // Переполнение float на входе не превращается в inf/NaN.
  const float huge_days = nd::spoil_ratio_for_shelf_life(std::numeric_limits<float>::max(), 1.0f);
  REQUIRE(std::isfinite(huge_days));
  REQUIRE(huge_days > 1.0f);

  // Непортящийся или мусорный срок — доля 0 («не портится», как в items).
  REQUIRE(nd::spoil_ratio_for_shelf_life(1.0f, 0.0f) == 0.0f);
  REQUIRE(nd::spoil_ratio_for_shelf_life(1.0f, -kDay) == 0.0f);
  REQUIRE(nd::spoil_ratio_for_shelf_life(1.0f, std::numeric_limits<float>::quiet_NaN()) == 0.0f);
  REQUIRE(nd::spoil_ratio_for_shelf_life(1.0f, std::numeric_limits<float>::infinity()) == 0.0f);
  REQUIRE(nd::spoil_ratio_for_shelf_life(1.0f, -std::numeric_limits<float>::infinity()) == 0.0f);

  // Мусорное/нулевое время — доля 0.
  REQUIRE(nd::spoil_ratio_for_shelf_life(0.0f, kMeatShelfS) == 0.0f);
  REQUIRE(nd::spoil_ratio_for_shelf_life(-1.0f, kMeatShelfS) == 0.0f);
  REQUIRE(nd::spoil_ratio_for_shelf_life(std::numeric_limits<float>::quiet_NaN(), kMeatShelfS) ==
          0.0f);
  REQUIRE(nd::spoil_ratio_for_shelf_life(std::numeric_limits<float>::infinity(), kMeatShelfS) ==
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

TEST_CASE("sim_food: spoil_food accumulates fractional loss across calls", "[sim_food]") {
  // 10 вызовов с долей 0.05 на 10 шт.: каждый вызов теряет 0.5 шт. и
  // списывает 0 целых, но остаток копится — суммарно уходит 5 шт., как при
  // одном вызове с долей 0.5.
  nd::FoodStock daily;
  REQUIRE(daily.add(1, 10) == 10);
  std::uint32_t removed_daily = 0;
  for (int i = 0; i < 10; ++i) {
    removed_daily += nd::spoil_food(daily, 0.05f);
  }
  REQUIRE(removed_daily == 5);
  REQUIRE(daily.count_of(1) == 5);

  nd::FoodStock once;
  REQUIRE(once.add(1, 10) == 10);
  REQUIRE(nd::spoil_food(once, 0.5f) == 5);
  REQUIRE(once.count_of(1) == 5);

  // 100 дневных шагов по 1/180 срока пеммикана == половина срока (90 суток).
  nd::FoodStock pemmican_daily;
  REQUIRE(pemmican_daily.add(1, 100) == 100);
  for (int day = 0; day < 90; ++day) {
    nd::spoil_day(pemmican_daily, 1.0f, kPemmicanShelfS);
  }
  nd::FoodStock pemmican_once;
  REQUIRE(pemmican_once.add(1, 100) == 100);
  nd::spoil_day(pemmican_once, 90.0f, kPemmicanShelfS);
  REQUIRE(pemmican_daily.count_of(1) == 50);
  REQUIRE(pemmican_daily.count_of(1) == pemmican_once.count_of(1));
}

TEST_CASE("sim_food: spoilage is additive over time", "[sim_food]") {
  // Пеммикан (180 сут): 180 дневных вызовов дают тот же итог, что один вызов
  // на 180 суток — партия исчезает целиком.
  nd::FoodStock daily_pemmican;
  REQUIRE(daily_pemmican.add(1, 100) == 100);
  std::uint32_t removed_daily_pemmican = 0;
  for (int day = 0; day < 180; ++day) {
    removed_daily_pemmican += nd::spoil_day(daily_pemmican, 1.0f, kPemmicanShelfS);
  }
  nd::FoodStock once_pemmican;
  REQUIRE(once_pemmican.add(1, 100) == 100);
  const std::uint32_t removed_once_pemmican = nd::spoil_day(once_pemmican, 180.0f, kPemmicanShelfS);

  REQUIRE(removed_once_pemmican == 100);
  REQUIRE(removed_daily_pemmican == 100);
  REQUIRE(once_pemmican.count_of(1) == 0);
  REQUIRE(daily_pemmican.count_of(1) == 0);
  REQUIRE(daily_pemmican.empty());
  REQUIRE(once_pemmican.empty());

  // Консервы (3650 сут): 3650 дневных вызовов == один вызов на 3650 суток.
  nd::FoodStock daily_canned;
  REQUIRE(daily_canned.add(2, 100) == 100);
  std::uint32_t removed_daily_canned = 0;
  for (int day = 0; day < 3650; ++day) {
    removed_daily_canned += nd::spoil_day(daily_canned, 1.0f, kCannedShelfS);
  }
  nd::FoodStock once_canned;
  REQUIRE(once_canned.add(2, 100) == 100);
  const std::uint32_t removed_once_canned = nd::spoil_day(once_canned, 3650.0f, kCannedShelfS);

  REQUIRE(removed_once_canned == 100);
  REQUIRE(removed_daily_canned == 100);
  REQUIRE(once_canned.count_of(2) == 0);
  REQUIRE(daily_canned.count_of(2) == 0);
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
  // Непрерывный остаток > 0, поэтому при неполной доле последняя штука не
  // «испаряется» половиной.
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
  // Пеммикан (180 сут): за 90 дневных вызовов (полсрока) теряется половина,
  // как и при одном вызове на полсрока (дробный остаток копится).
  for (int day = 0; day < 90; ++day) {
    nd::spoil_day(pemmican, 1.0f, kPemmicanShelfS);
  }
  REQUIRE(pemmican.count_of(1) == 50);
  REQUIRE(pemmican.total() == 150);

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

TEST_CASE("sim_food: spoil state is copied and reset with a stack", "[sim_food]") {
  // Копия склада несёт накопленный остаток порчи.
  nd::FoodStock original;
  REQUIRE(original.add(1, 100) == 100);
  REQUIRE(nd::spoil_day(original, 1.0f, kPemmicanShelfS) == 0); // остаток накоплен
  nd::FoodStock copy = original;
  REQUIRE(nd::spoil_day(original, 180.0f, kPemmicanShelfS) == 100);
  REQUIRE(nd::spoil_day(copy, 180.0f, kPemmicanShelfS) == 100);
  REQUIRE(original.empty());
  REQUIRE(copy.empty());

  // Удаление позиции (полный take) сбрасывает остаток: новый запас свежий.
  nd::FoodStock stock;
  REQUIRE(stock.add(1, 100) == 100);
  REQUIRE(nd::spoil_day(stock, 1.0f, kPemmicanShelfS) == 0);
  REQUIRE(stock.take(1, 100) == 100);
  REQUIRE(stock.empty());
  REQUIRE(stock.add(1, 100) == 100);
  REQUIRE(nd::spoil_day(stock, 180.0f, kPemmicanShelfS) == 100);
  REQUIRE(stock.empty());

  // Частичный take сохраняет возраст оставшихся штук (долю остатка).
  nd::FoodStock partial;
  REQUIRE(partial.add(2, 100) == 100);
  REQUIRE(nd::spoil_day(partial, 45.0f, kPemmicanShelfS) == 25); // 100 -> 75
  REQUIRE(partial.take(2, 50) == 50);                            // 75 -> 25
  REQUIRE(partial.count_of(2) == 25);
  // Ещё полсрока (доля 0.5): остаётся ceil(25 * (1 - 0.5 / 0.75)) = 9 штук.
  REQUIRE(nd::spoil_day(partial, 90.0f, kPemmicanShelfS) == 16);
  REQUIRE(partial.count_of(2) == 9);

  // clear() тоже сбрасывает состояние порчи.
  nd::FoodStock cleared;
  REQUIRE(cleared.add(3, 100) == 100);
  REQUIRE(nd::spoil_day(cleared, 1.0f, kPemmicanShelfS) == 0);
  cleared.clear();
  REQUIRE(cleared.empty());
  REQUIRE(cleared.add(3, 100) == 100);
  REQUIRE(nd::spoil_day(cleared, 180.0f, kPemmicanShelfS) == 100);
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

TEST_CASE("sim_food: fresh/stored buckets spoil additively by D-019 (M47)", "[sim_food]") {
  // Сроки ведер: fresh 14 суток (1/14 в сутки), stored 180 суток (1/180 в сутки).
  REQUIRE(close_to(nd::spoil_ratio_for_shelf_life(1.0f, 14.0f * nd::kSecondsPerDay), 1.0f / 14.0f,
                   1.0e-7f));
  REQUIRE(close_to(nd::spoil_ratio_for_shelf_life(1.0f, 180.0f * nd::kSecondsPerDay), 1.0f / 180.0f,
                   1.0e-7f));

  // 100 порций stored (180 суток): за 1 сутки 0 целых, double-остаток копится.
  nd::FoodStock stored;
  REQUIRE(stored.add(1, 100) == 100);
  REQUIRE(nd::spoil_day(stored, 1.0f, 180.0f * nd::kSecondsPerDay) == 0);
  REQUIRE(stored.count_of(1) == 100);
  const nd::FoodStack& stack = stored.stacks()[0];
  REQUIRE(stack.spoil_fresh == 100.0);
  REQUIRE((stack.spoil_remaining > 99.0 && stack.spoil_remaining < 100.0));
  REQUIRE(static_cast<std::uint32_t>(std::ceil(stack.spoil_remaining)) == stack.count);

  // 180 суточных вызовов теряют все 100 (как один вызов на 180 суток).
  nd::FoodStorage daily;
  REQUIRE(daily.add(nd::FoodBucket::Stored, 100) == 100);
  std::uint32_t removed_daily = 0;
  for (int day = 0; day < 180; ++day) {
    removed_daily += daily.spoil_day(1.0f);
  }
  nd::FoodStorage once;
  REQUIRE(once.add(nd::FoodBucket::Stored, 100) == 100);
  const std::uint32_t removed_once = once.spoil_day(180.0f);
  REQUIRE(removed_daily == 100);
  REQUIRE(removed_once == 100);
  REQUIRE(daily.stored() == 0);
  REQUIRE(once.stored() == 0);
  REQUIRE(daily.empty());

  // За 90 суток stored теряет половину (50 из 100).
  nd::FoodStorage half;
  REQUIRE(half.add(nd::FoodBucket::Stored, 100) == 100);
  std::uint32_t removed_90 = 0;
  for (int day = 0; day < 90; ++day) {
    removed_90 += half.spoil_day(1.0f);
  }
  REQUIRE(removed_90 == 50);
  REQUIRE(half.stored() == 50);

  // fresh: 100 за сутки теряют 7 целых (100/14 = 7.14, остаток ceil = 93).
  nd::FoodStorage fresh;
  REQUIRE(fresh.add(nd::FoodBucket::Fresh, 100) == 100);
  REQUIRE(fresh.spoil_day(1.0f) == 7);
  REQUIRE(fresh.fresh() == 93);

  // Малая партия fresh = 10 за 14 суточных вызовов теряет все 10.
  nd::FoodStorage small;
  REQUIRE(small.add(nd::FoodBucket::Fresh, 10) == 10);
  REQUIRE(small.spoil_day(1.0f) == 0);
  std::uint32_t removed_small = 0;
  for (int day = 1; day < 14; ++day) {
    removed_small += small.spoil_day(1.0f);
  }
  REQUIRE(removed_small == 10);
  REQUIRE(small.fresh() == 0);

  // Потребление берёт сначала fresh, затем stored; переполнение не принимается.
  nd::FoodStorage storage(150);
  REQUIRE(storage.add(nd::FoodBucket::Fresh, 100) == 100);
  REQUIRE(storage.add(nd::FoodBucket::Stored, 100) == 50);
  REQUIRE(storage.total() == 150);
  REQUIRE(storage.fresh() == 100);
  REQUIRE(storage.stored() == 50);
  REQUIRE(storage.take(120) == 120);
  REQUIRE(storage.fresh() == 0);
  REQUIRE(storage.stored() == 30);
  REQUIRE(storage.take(100) == 30);
  REQUIRE(storage.empty());

  // Средняя дробная порча: 100 fresh и 900 stored за сутки.
  nd::FoodStorage mixed;
  REQUIRE(mixed.add(nd::FoodBucket::Fresh, 100) == 100);
  REQUIRE(mixed.add(nd::FoodBucket::Stored, 900) == 900);
  const double mixed_spoil = mixed.spoil_per_day(1.0f);
  REQUIRE((mixed_spoil > 12.13 && mixed_spoil < 12.16));
  REQUIRE(nd::spoil_per_day_units(100, 900) > 12.13);
  REQUIRE(nd::spoil_per_day_units(100, 900) < 12.16);
}
