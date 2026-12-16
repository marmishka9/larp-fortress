// tests/sim/food/test_spoil_perf.cpp — бюджет порчи (M43-FOOD-03).
//
// Сценарий: склад из 250 позиций по 40 штук = 10 000 порций. Один вызов
// spoil_food() / spoil_day() (доля от срока хранения) должен укладываться в
// 2 мс (Debug) — это бюджет из acceptance задачи, а не перф-гейт всего тика.
//
// Модель аддитивна по времени: каждая позиция хранит непрерывный остаток
// (1e-9 предмета), вызов вычитает fresh * доля и списывает целые штуки по
// ceil; clear() + fill_stock() перед каждым прогоном сбрасывают остаток,
// поэтому замеры не зависят от предыдущих шагов.
//
// Склад пересоздаётся до замера (наполнение не входит в sample), замер — p95
// по прогонам, чтобы разовый промах планировщика не маскировал хвост.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

#include "food.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr std::size_t kStacks = 250;
constexpr std::uint32_t kPerStack = 40;
constexpr std::size_t kRuns = 200;
constexpr double kBudgetMs = 2.0;

// 10 000 порций: 250 позиций по 40 штук.
void fill_stock(nd::FoodStock& stock) {
  for (std::size_t i = 0; i < kStacks; ++i) {
    stock.add(static_cast<nd::DefId>(i + 1), kPerStack);
  }
}

// Чётные позиции — сушёные (10 суток), нечётные — консервы (1000 суток).
float half_preserved_shelf(nd::DefId item, const void* context) {
  (void)context;
  constexpr float kDay = nd::kSecondsPerDay;
  return (item % 2u) == 0u ? 10.0f * kDay : 1000.0f * kDay;
}

double p95_of(std::vector<double>& samples) {
  std::sort(samples.begin(), samples.end());
  return samples[(samples.size() * 95u) / 100u];
}

} // namespace

TEST_CASE("sim_food: 10k portions spoil within 2 ms (debug)", "[sim_food][perf]") {
  nd::FoodStock stock;

  std::vector<double> uniform(kRuns);
  std::vector<double> preserved(kRuns);
  std::uint64_t checksum = 0;

  for (std::size_t run = 0; run < kRuns; ++run) {
    stock.clear();
    fill_stock(stock);
    auto start = std::chrono::steady_clock::now();
    checksum += nd::spoil_food(stock, 0.5f);
    auto end = std::chrono::steady_clock::now();
    uniform[run] = std::chrono::duration<double, std::milli>(end - start).count();

    stock.clear();
    fill_stock(stock);
    start = std::chrono::steady_clock::now();
    checksum += nd::spoil_day(stock, 1.0f, &half_preserved_shelf, nullptr);
    end = std::chrono::steady_clock::now();
    preserved[run] = std::chrono::duration<double, std::milli>(end - start).count();
  }
  stock.clear();

  // Результат наблюдаем, иначе оптимизатор вправе выкинуть вызовы.
  REQUIRE(checksum > 0);

  const double uniform_p95 = p95_of(uniform);
  const double preserved_p95 = p95_of(preserved);
  std::printf("sim_food spoil perf: %zu portions, spoil_food p95=%.3f ms, "
              "spoil_day p95=%.3f ms\n",
              static_cast<std::size_t>(kStacks) * kPerStack, uniform_p95, preserved_p95);

  REQUIRE(uniform_p95 < kBudgetMs);
  REQUIRE(preserved_p95 < kBudgetMs);
}

TEST_CASE("sim_food: 10k portions in fresh/stored buckets spoil within 2 ms (debug)",
          "[sim_food][perf]") {
  constexpr std::int64_t kBucketCap = 10000;
  constexpr std::int64_t kPerBucket = 5000;
  constexpr std::size_t kBucketRuns = 200;
  nd::FoodStorage storage(kBucketCap);
  std::vector<double> samples(kBucketRuns);
  std::uint64_t checksum = 0;

  for (std::size_t run = 0; run < kBucketRuns; ++run) {
    storage.clear();
    storage.add(nd::FoodBucket::Fresh, kPerBucket);
    storage.add(nd::FoodBucket::Stored, kPerBucket);
    auto start = std::chrono::steady_clock::now();
    checksum += storage.spoil_day(1.0f);
    auto end = std::chrono::steady_clock::now();
    samples[run] = std::chrono::duration<double, std::milli>(end - start).count();
  }
  storage.clear();

  REQUIRE(checksum > 0);
  const double buckets_p95 = p95_of(samples);
  std::printf("sim_food buckets perf: 10000 portions, spoil_day p95=%.3f ms\n", buckets_p95);
  REQUIRE(buckets_p95 < kBudgetMs);
}
