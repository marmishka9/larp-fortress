// tests/economy/market/test_market_history.cpp — тесты задачи M30-MARKET-02.
//
// Зона: tests/economy/market/** (AGENTS.md §2). Контракт: contracts/economy.hpp.
//
// Покрытие:
//   * update_daily пишет ровно одну точку истории за день на товар (кольцо не
//     растёт: после 40 и после 200 дней отдаётся не больше kHistoryDays);
//   * history(good, out, capacity) отдаёт свежие первыми, уважает capacity и
//     совпадает с реально наблюдавшимися ценами закрытия;
//   * trend(good, days) положительный при росте, отрицательный при падении,
//     ровно 0 при плоскости, 0 при окне меньше двух точек и для несуществующего
//     товара;
//   * volume(good) копит фактические units buy + sell, неудачные сделки объём
//     не двигают, reset_history/reset_defaults обнуляют кольца и объёмы;
//   * 10k товаров × день укладываются в 2 мс Debug (acceptance M30-MARKET-02),
//     под ASan/UBSan бюджет ослаблен, как в других зонах.
//
// Бюджеты — docs/PERFORMANCE.md §2 и acceptance задачи. Кольцо предвыделено
// в конструкторе, поэтому дневной цикл не аллоцирует (это же проверяет ASan).

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>

#include "market.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace market = nd::market;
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

TEST_CASE("economy_market: history records one close per day, freshest first", "[economy_market]") {
  constexpr GoodCategory kGood = GoodCategory::Grain;
  constexpr int kDays = 40;
  constexpr std::size_t kWindow = market::kHistoryDays;

  MarketSystem market;
  market.set_daily_noise(0.2f); // гарантируем разные цены закрытия

  std::array<float, kWindow> buf{};
  REQUIRE(market.history(kGood, buf.data(), buf.size()) == 0);
  REQUIRE(close(market.trend(kGood, kWindow), 0.0f));

  std::array<float, kDays> seen{};
  for (int day = 0; day < kDays; ++day) {
    market.update_daily();
    seen[static_cast<std::size_t>(day)] = market.price(kGood);

    const std::size_t written = market.history(kGood, buf.data(), buf.size());
    const std::size_t expected = std::min<std::size_t>(static_cast<std::size_t>(day) + 1, kWindow);
    REQUIRE(written == expected);
    // Свежая точка — цена закрытия последнего update_daily.
    REQUIRE(buf[0] == market.price(kGood));
    // Порядок строго обратный: buf[t] — цена (written-1-t) дней назад.
    for (std::size_t t = 0; t < written; ++t) {
      REQUIRE(buf[t] == seen[static_cast<std::size_t>(day) - t]);
    }
  }

  // Окно ограничено capacity: 30 точек есть, 5 — только 5.
  std::array<float, 5> small{};
  REQUIRE(market.history(kGood, small.data(), small.size()) == small.size());
  REQUIRE(small[0] == seen[kDays - 1]);
  REQUIRE(small[4] == seen[kDays - 5]);

  // trend по двум свежим точкам и по всему окну совпадает с ручным расчётом.
  const float newest = seen[kDays - 1];
  const float previous = seen[kDays - 2];
  const float oldest = seen[kDays - static_cast<int>(kWindow)];
  REQUIRE(close(market.trend(kGood, 2), (newest - previous) / previous, 1e-6f));
  REQUIRE(close(market.trend(kGood, kWindow), (newest - oldest) / oldest, 1e-6f));
  REQUIRE(market.trend(kGood, 1) == 0.0f);        // окно из одной точки
  REQUIRE(market.trend(kGood, 0) == 0.0f);        // пустое окно
  REQUIRE(market.trend(100000, kWindow) == 0.0f); // нет товара
}

TEST_CASE("economy_market: history is a fixed ring that never grows", "[economy_market]") {
  constexpr GoodCategory kGood = GoodCategory::Ore;
  constexpr std::size_t kWindow = market::kHistoryDays;

  MarketSystem market;
  std::array<float, kWindow> buf{};

  REQUIRE(market.history(kGood, buf.data(), 0) == 0);
  REQUIRE(market.history(kGood, nullptr, buf.size()) == 0);
  REQUIRE(market.history(100000, buf.data(), buf.size()) == 0);

  for (int day = 0; day < 200; ++day) {
    market.update_daily();
  }
  REQUIRE(market.history(kGood, buf.data(), buf.size()) == kWindow);
  REQUIRE(market.history(kGood, buf.data(), 100) == kWindow); // больше окна не отдаём
  REQUIRE(buf[0] == market.price(kGood));

  const float price_before = market.price(kGood);
  market.reset_history();
  REQUIRE(market.history(kGood, buf.data(), buf.size()) == 0);
  REQUIRE(market.volume(kGood) == 0.0);
  REQUIRE(close(market.trend(kGood, kWindow), 0.0f));
  REQUIRE(close(market.price(kGood), price_before)); // цены сброс истории не трогает

  // После сброса кольцо пишется заново с нуля.
  market.update_daily();
  market.update_daily();
  REQUIRE(market.history(kGood, buf.data(), buf.size()) == 2);

  // reset_defaults тоже очищает историю и объёмы.
  market.reset_defaults();
  REQUIRE(market.history(kGood, buf.data(), buf.size()) == 0);
  REQUIRE(market.volume(kGood) == 0.0);
}

TEST_CASE("economy_market: trend rises, falls and stays flat", "[economy_market]") {
  constexpr GoodCategory kGood = GoodCategory::Ore; // season_bias 0: равновесие точное
  constexpr int kDays = 6;

  // Дефицит: pressure зажата в потолок, цена растёт к max_price.
  MarketSystem up;
  up.set_supply(kGood, 1.0f);
  up.set_demand(kGood, 1000.0f);
  for (int day = 0; day < kDays; ++day) {
    up.update_daily();
  }
  REQUIRE(up.price(kGood) > up.base_price(kGood));
  REQUIRE(up.trend(kGood, static_cast<std::size_t>(kDays)) > 0.0f);

  // Избыток: pressure зажата в минимум, цена падает к min_price.
  MarketSystem down;
  down.set_supply(kGood, 1000.0f);
  down.set_demand(kGood, 1.0f);
  for (int day = 0; day < kDays; ++day) {
    down.update_daily();
  }
  REQUIRE(down.price(kGood) < down.base_price(kGood));
  REQUIRE(down.trend(kGood, static_cast<std::size_t>(kDays)) < 0.0f);

  // Плоско: каждый день возвращаем точное равновесие (ratio == 1, target ==
  // price), цена не меняется ни на бит.
  MarketSystem flat;
  const float flat_price = flat.price(kGood);
  for (int day = 0; day < kDays; ++day) {
    flat.set_supply(kGood, 100.0f);
    flat.set_demand(kGood, 100.0f + market::kSupplyEpsilon);
    flat.update_daily();
    REQUIRE(flat.price(kGood) == flat_price);
  }
  REQUIRE(flat.trend(kGood, static_cast<std::size_t>(kDays)) == 0.0f);
  REQUIRE(flat.trend(kGood, market::kHistoryDays) == 0.0f);

  // Плоский рынок с одной точкой истории тренда не даёт в принципе.
  MarketSystem fresh;
  REQUIRE(fresh.trend(kGood, market::kHistoryDays) == 0.0f);
  fresh.update_daily();
  REQUIRE(fresh.trend(kGood, market::kHistoryDays) == 0.0f);
}

TEST_CASE("economy_market: volume accumulates actual buy and sell units", "[economy_market]") {
  constexpr GoodCategory kGood = GoodCategory::Ore;

  MarketSystem market;
  REQUIRE(market.volume(kGood) == 0.0);

  const MarketSystem::TradeResult bought = market.buy(kGood, 10.0f);
  REQUIRE(bought.ok);
  REQUIRE(market.volume(kGood) == 10.0);

  const MarketSystem::TradeResult sold = market.sell(kGood, 25.0f);
  REQUIRE(sold.ok);
  REQUIRE(market.volume(kGood) == 35.0);

  // Неудачные сделки объём не двигают.
  REQUIRE_FALSE(market.buy(kGood, -1.0f).ok);
  REQUIRE_FALSE(market.sell(kGood, 0.0f).ok);
  REQUIRE(market.volume(kGood) == 35.0);

  // Покупка больше supply забирает только доступное: в объём идёт факт.
  MarketSystem thin;
  thin.set_supply(kGood, 3.0f);
  const MarketSystem::TradeResult limited = thin.buy(kGood, 100.0f);
  REQUIRE(limited.ok);
  REQUIRE(close(static_cast<float>(thin.volume(kGood)), 3.0f));
  REQUIRE_FALSE(thin.buy(kGood, 1.0f).ok);
  REQUIRE(close(static_cast<float>(thin.volume(kGood)), 3.0f));

  // Дневной цикл объём не трогает; reset_history обнуляет.
  market.update_daily();
  REQUIRE(market.volume(kGood) == 35.0);
  market.reset_history();
  REQUIRE(market.volume(kGood) == 0.0);

  // Нет торговли / нет товара — 0.
  REQUIRE(market.volume(GoodCategory::Grain) == 0.0);
  REQUIRE(market.volume(100000) == 0.0);
}

TEST_CASE("economy_market: 10k goods daily update fits the budget", "[economy_market][perf]") {
  constexpr std::size_t kGoods = 10000;
  constexpr int kDays = 10;
  constexpr int kRuns = 3;

  MarketSystem market(0, kGoods);
  REQUIRE(market.good_count() == kGoods);
  for (int day = 0; day < 3; ++day) { // прогрев вне выборки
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
  const double per_day_ms = best_ms / static_cast<double>(kDays);

  std::array<float, market::kHistoryDays> buf{};
  REQUIRE(market.history(kGoods - 1, buf.data(), buf.size()) == market::kHistoryDays);
  REQUIRE(buf[0] == market.price(kGoods - 1));

  std::printf("economy_market: %zu goods, %.4f ms/day (best of %d, budget check below)\n", kGoods,
              per_day_ms, kRuns);

#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  // Санитайзеры замедляют код в разы: бюджет проверяется в обычной сборке.
  constexpr double kBudgetMsPerDay = 20.0;
#elif defined(NDEBUG)
  constexpr double kBudgetMsPerDay = 0.5;
#else
  constexpr double kBudgetMsPerDay = 2.0; // acceptance M30-MARKET-02: Debug < 2 мс
#endif
  REQUIRE(per_day_ms < kBudgetMsPerDay);
}
