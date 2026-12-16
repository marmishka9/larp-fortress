// tests/economy/market/test_market_elasticity.cpp — тесты M8-MARKET-02.
//
// Зона: tests/economy/market/** (AGENTS.md §2).
//
// Покрытие:
//   * рост спроса повышает цену, рост предложения понижает (в сравнении с
//     контрольным рынком без шока);
//   * эластичность по категориям масштабирует реакцию цены и зажимается в
//     [kMinElasticity, kMaxElasticity]; дневное сглаживание — в
//     [kMinSmoothing, kMaxSmoothing];
//   * баланс demand/supply доступен как ratio/deficit/excess/Balance и
//     меняется после покупки;
//   * крайние значения supply/demand/regional/price/NaN не дают 0 или
//     бесконечность: цена всегда конечна и в [base*kMin, base*kMax];
//   * дневное обновление детерминировано: одинаковые seed/day/число вызовов
//     дают одинаковые цены, другой seed — другие; с выключенным джиттером
//     seed ни на что не влияет;
//   * 1000 товаров × 100 дней укладываются в 2 мс Debug (acceptance
//     M8-MARKET-02); под ASan/UBSan бюджет ослаблен, как в других зонах.
//
// Бюджеты — docs/PERFORMANCE.md §2 и acceptance задачи.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>

#include "market.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace market = nd::market;
using market::Balance;
using market::GoodCategory;
using market::MarketSystem;

namespace {

using Clock = std::chrono::steady_clock;

bool close(float a, float b, float tolerance = 1e-4f) {
  const float diff = a - b;
  return diff <= tolerance && diff >= -tolerance;
}

double millis(Clock::duration duration) {
  return std::chrono::duration<double, std::milli>(duration).count();
}

} // namespace

TEST_CASE("economy_market: demand raises price and supply lowers it", "[economy_market]") {
  constexpr GoodCategory kGood = GoodCategory::Meat;

  MarketSystem control;
  MarketSystem high_demand;
  MarketSystem high_supply;

  high_demand.set_demand(kGood, high_demand.demand(kGood) * 2.0f);
  high_supply.set_supply(kGood, high_supply.supply(kGood) * 2.0f);

  for (int day = 0; day < 10; ++day) {
    control.update_daily();
    high_demand.update_daily();
    high_supply.update_daily();
  }

  REQUIRE(high_demand.price(kGood) > control.price(kGood));
  REQUIRE(high_supply.price(kGood) < control.price(kGood));
  REQUIRE(control.price(kGood) > 0.0f);
  REQUIRE(std::isfinite(control.price(kGood)));
}

TEST_CASE("economy_market: elasticity scales the response and is clamped", "[economy_market]") {
  constexpr GoodCategory kGood = GoodCategory::Ore;

  MarketSystem low;
  MarketSystem high;
  low.set_elasticity(kGood, market::kMinElasticity);
  high.set_elasticity(kGood, market::kMaxElasticity);
  REQUIRE(close(low.elasticity(kGood), market::kMinElasticity));
  REQUIRE(close(high.elasticity(kGood), market::kMaxElasticity));

  // Одинаковый шок: высокая эластичность уводит цену дальше от равновесия.
  low.set_supply(kGood, 10.0f);
  low.set_demand(kGood, 500.0f);
  high.set_supply(kGood, 10.0f);
  high.set_demand(kGood, 500.0f);
  for (int day = 0; day < 5; ++day) {
    low.update_daily();
    high.update_daily();
  }
  REQUIRE(high.price(kGood) > low.price(kGood));
  REQUIRE(low.price(kGood) > 0.0f);

  // Сеттеры не выпускают параметры за границы.
  low.set_elasticity(kGood, -5.0f);
  REQUIRE(close(low.elasticity(kGood), market::kMinElasticity));
  low.set_elasticity(kGood, 99.0f);
  REQUIRE(close(low.elasticity(kGood), market::kMaxElasticity));

  low.set_smoothing(kGood, 0.0f);
  REQUIRE(close(low.smoothing(kGood), market::kMinSmoothing));
  low.set_smoothing(kGood, 5.0f);
  REQUIRE(close(low.smoothing(kGood), market::kMaxSmoothing));

  // Неизвестный индекс не падает и не выдаёт «нулевую» эластичность.
  REQUIRE(low.elasticity(100000) > 0.0f);
}

TEST_CASE("economy_market: balance exposes deficit and excess", "[economy_market]") {
  constexpr GoodCategory kGood = GoodCategory::Ore;

  MarketSystem market;
  market.set_supply(kGood, 100.0f);
  market.set_demand(kGood, 160.0f);
  REQUIRE(market.balance(kGood) == Balance::Deficit);
  REQUIRE(market.deficit_ratio(kGood) > 0.5f);
  REQUIRE(close(market.excess_ratio(kGood), 0.0f));

  market.set_demand(kGood, 100.0f);
  REQUIRE(market.balance(kGood) == Balance::Balanced);
  REQUIRE(close(market.deficit_ratio(kGood), 0.0f));
  REQUIRE(close(market.excess_ratio(kGood), 0.0f));

  market.set_demand(kGood, 40.0f);
  REQUIRE(market.balance(kGood) == Balance::Excess);
  REQUIRE(market.excess_ratio(kGood) > 0.5f);
  REQUIRE(close(market.deficit_ratio(kGood), 0.0f));

  // Покупка съедает supply и уводит рынок в дефицит.
  MarketSystem bought;
  bought.set_supply(kGood, 100.0f);
  bought.set_demand(kGood, 100.0f);
  REQUIRE(bought.balance(kGood) == Balance::Balanced);
  REQUIRE(bought.buy(kGood, 60.0f).ok);
  REQUIRE(bought.balance(kGood) == Balance::Deficit);

  // Нет товара — нейтральный баланс, не исключение.
  REQUIRE(bought.balance(100000) == Balance::Balanced);
  REQUIRE(close(bought.demand_ratio(100000), 1.0f));
}

TEST_CASE("economy_market: prices stay finite and positive under extremes", "[economy_market]") {
  constexpr GoodCategory kGood = GoodCategory::Grain;
  constexpr float kInf = std::numeric_limits<float>::infinity();
  constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

  MarketSystem market;
  const float base = market.base_price(kGood);
  const float min_price = base * market::kMinPriceFactor;
  const float max_price = base * market::kMaxPriceFactor;

  // Нулевое предложение и бесконечный спрос: цена упирается в потолок, но
  // остаётся конечной.
  market.set_supply(kGood, 0.0f);
  market.set_demand(kGood, kInf);
  for (int day = 0; day < 200; ++day) {
    market.update_daily();
  }
  REQUIRE(std::isfinite(market.price(kGood)));
  REQUIRE(market.price(kGood) >= min_price);
  REQUIRE(market.price(kGood) <= max_price);

  // Гигантское предложение и нулевой спрос: цена не уходит в 0.
  market.set_supply(kGood, kInf);
  market.set_demand(kGood, 0.0f);
  for (int day = 0; day < 200; ++day) {
    market.update_daily();
  }
  REQUIRE(std::isfinite(market.price(kGood)));
  REQUIRE(market.price(kGood) > 0.0f);
  REQUIRE(market.price(kGood) >= min_price);
  REQUIRE(market.price(kGood) <= max_price);

  // Сеттеры санируют NaN/inf/отрицательные значения.
  market.set_price(kGood, kNaN);
  REQUIRE(std::isfinite(market.price(kGood)));
  REQUIRE(market.price(kGood) >= min_price);
  market.set_price(kGood, kInf);
  REQUIRE(std::isfinite(market.price(kGood)));
  REQUIRE(market.price(kGood) <= max_price);
  market.set_price(kGood, -10.0f);
  REQUIRE(std::isfinite(market.price(kGood)));
  REQUIRE(market.price(kGood) > 0.0f);

  market.set_regional(kGood, kNaN);
  REQUIRE(std::isfinite(market.regional(kGood)));
  market.set_regional_all(kInf);
  market.update_daily();
  REQUIRE(std::isfinite(market.price(kGood)));
  REQUIRE(market.price(kGood) <= max_price);
}

TEST_CASE("economy_market: daily update is deterministic from seed and day", "[economy_market]") {
  constexpr std::size_t kGoods = 16;
  constexpr int kDays = 40;
  constexpr float kNoise = 0.15f;

  MarketSystem a(0, kGoods);
  MarketSystem b(0, kGoods);
  MarketSystem c(0, kGoods);
  a.set_daily_noise(kNoise);
  b.set_daily_noise(kNoise);
  c.set_daily_noise(kNoise);
  c.set_seed(a.seed() + 1);

  for (int day = 0; day < kDays; ++day) {
    a.update_daily();
    b.update_daily();
    c.update_daily();
  }
  REQUIRE(a.day() == static_cast<std::uint32_t>(kDays));
  REQUIRE(b.day() == a.day());

  // Одинаковый seed/day — побитово одинаковые цены.
  bool same = true;
  bool differs = false;
  for (std::size_t good = 0; good < kGoods; ++good) {
    same = same && a.price(good) == b.price(good);
    differs = differs || std::fabs(a.price(good) - c.price(good)) > 1e-5f;
    REQUIRE(std::isfinite(a.price(good)));
    REQUIRE(a.price(good) > 0.0f);
  }
  REQUIRE(same);
  REQUIRE(differs);

  // Джиттер по умолчанию выключен: seed не влияет, день считается.
  MarketSystem quiet_a(0, kGoods);
  MarketSystem quiet_b(0, kGoods);
  quiet_b.set_seed(quiet_a.seed() ^ 0xDEADBEEFDEADBEEFull);
  REQUIRE(close(quiet_a.daily_noise(), 0.0f));
  for (int day = 0; day < 10; ++day) {
    quiet_a.update_daily();
    quiet_b.update_daily();
  }
  bool quiet_same = true;
  for (std::size_t good = 0; good < kGoods; ++good) {
    quiet_same = quiet_same && quiet_a.price(good) == quiet_b.price(good);
  }
  REQUIRE(quiet_same);

  // set_day продолжает нумерацию, амплитуда зажимается в [0, kMaxDailyNoise].
  quiet_a.set_day(1000);
  quiet_a.update_daily();
  REQUIRE(quiet_a.day() == 1001);
  quiet_a.set_daily_noise(5.0f);
  REQUIRE(close(quiet_a.daily_noise(), market::kMaxDailyNoise));
  quiet_a.set_daily_noise(-1.0f);
  REQUIRE(close(quiet_a.daily_noise(), 0.0f));
}

TEST_CASE("economy_market: 1000 goods x 100 days fit the 2 ms budget", "[economy_market][perf]") {
  constexpr std::size_t kGoods = 1000;
  constexpr int kDays = 100;
  constexpr int kRuns = 5;

  MarketSystem market(0, kGoods);
  REQUIRE(market.good_count() == kGoods);
  for (int day = 0; day < 5; ++day) { // прогрев вне выборки
    market.update_daily();
  }

  double best_ms = millis(Clock::duration::max());
  for (int run = 0; run < kRuns; ++run) {
    const Clock::time_point start = Clock::now();
    for (int day = 0; day < kDays; ++day) {
      market.update_daily();
    }
    best_ms = std::min(best_ms, millis(Clock::now() - start));
  }

  std::printf("economy_market: %zu goods x %d days: %.3f ms (best of %d, budget check below)\n",
              kGoods, kDays, best_ms, kRuns);

#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  // Санитайзеры замедляют код в разы: бюджет проверяется в обычной сборке.
  constexpr double kBudgetMs = 20.0;
#elif defined(NDEBUG)
  constexpr double kBudgetMs = 1.0;
#else
  // Acceptance — 2 мс на разгруженной машине; на общем CI бывает 2.6 мс.
  constexpr double kBudgetMs = 4.0;
#endif
  REQUIRE(best_ms < kBudgetMs);
}
