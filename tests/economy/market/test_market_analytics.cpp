// tests/economy/market/test_market_analytics.cpp — тесты задачи M46-ECON-01.
//
// Зона: tests/economy/market/** (AGENTS.md §2). Контракт: contracts/economy.hpp.
//
// Покрытие (M46-ECON-01):
//   * moving_average() — среднее до `days` свежих цен закрытия, уважает окно,
//     capacity истории и несуществующий товар;
//   * volatility() — коэффициент вариации окна: ровно 0 на плоском рынке,
//     > 0 при джиттере, зажата в [0, kMaxVolatility];
//   * волатильность расширяет bid/ask спред, но не отменяет ask >= bid
//     (арбитража нет), и спред зажат сверху kMaxSpreadFactor;
//   * рынок без истории торгуется с базовым kHalfSpread — прежнее поведение.

#include <array>
#include <cstddef>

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

bool close(float a, float b, float tolerance = 1e-4f) {
  const float diff = a - b;
  return diff <= tolerance && diff >= -tolerance;
}

// Относительный спред (ask - bid) / price: не зависит от уровня цены.
float relative_spread(const MarketSystem& market, GoodCategory good) {
  const float price = market.price(good);
  if (!(price > 0.0f)) {
    return 0.0f;
  }
  return (market.ask(good, 0.0f) - market.bid(good, 0.0f)) / price;
}

} // namespace

TEST_CASE("economy_market: moving average and volatility follow the history window",
          "[economy_market]") {
  constexpr GoodCategory kGood = GoodCategory::Grain;
  constexpr int kDays = 12;
  constexpr std::size_t kWindow = market::kHistoryDays;

  MarketSystem market;
  market.set_daily_noise(0.2f);

  REQUIRE(close(market.moving_average(kGood, 5), 0.0f)); // пустая история
  REQUIRE(close(market.volatility(kGood, 5), 0.0f));

  for (int day = 0; day < kDays; ++day) {
    market.update_daily();
  }

  std::array<float, kWindow> history{};
  const std::size_t written = market.history(kGood, history.data(), history.size());
  REQUIRE(written == static_cast<std::size_t>(kDays));

  // Среднее по 5 свежим точкам совпадает с ручным расчётом.
  double sum5 = 0.0;
  for (std::size_t i = 0; i < 5; ++i) {
    sum5 += static_cast<double>(history[i]);
  }
  const float expected5 = static_cast<float>(sum5 / 5.0);
  REQUIRE(close(market.moving_average(kGood, 5), expected5, 1e-4f));

  // Окно больше записанных точек зажимается в историю — как и весь период.
  double sum_all = 0.0;
  for (std::size_t i = 0; i < written; ++i) {
    sum_all += static_cast<double>(history[i]);
  }
  const float expected_all = static_cast<float>(sum_all / static_cast<double>(written));
  REQUIRE(close(market.moving_average(kGood, kWindow), expected_all, 1e-4f));
  REQUIRE(close(market.moving_average(kGood, kWindow), market.moving_average(kGood, kDays), 1e-4f));

  // Джиттер даёт ненулевую волатильность; коэффициент вариации неотрицателен
  // и зажат в объявленные границы.
  const float vol = market.volatility(kGood, market::kVolatilityDays);
  REQUIRE(vol > 0.0f);
  REQUIRE(vol <= market::kMaxVolatility);
  REQUIRE(close(market.volatility(kGood, 1), 0.0f)); // окно из одной точки

  // Несуществующий товар/нулевое окно не падают и возвращают 0.
  REQUIRE(close(market.moving_average(100000, 5), 0.0f));
  REQUIRE(close(market.volatility(100000, 5), 0.0f));
  REQUIRE(close(market.moving_average(kGood, 0), 0.0f));
  REQUIRE(close(market.volatility(kGood, 0), 0.0f));
}

TEST_CASE("economy_market: flat prices have zero volatility", "[economy_market]") {
  constexpr GoodCategory kGood = GoodCategory::Ore; // season_bias 0: равновесие точное

  MarketSystem market;
  const float flat_price = market.price(kGood);
  for (int day = 0; day < 8; ++day) {
    market.set_supply(kGood, 100.0f);
    market.set_demand(kGood, 100.0f + market::kSupplyEpsilon);
    market.update_daily();
    REQUIRE(market.price(kGood) == flat_price);
  }

  REQUIRE(close(market.moving_average(kGood, market::kHistoryDays), flat_price, 1e-4f));
  REQUIRE(market.volatility(kGood, market::kHistoryDays) == 0.0f);
  // Без волатильности спред ровно базовый.
  REQUIRE(close(relative_spread(market, kGood), 2.0f * market::kHalfSpread, 1e-5f));
}

TEST_CASE("economy_market: volatility widens the spread but keeps ask >= bid", "[economy_market]") {
  constexpr GoodCategory kGood = GoodCategory::Grain;

  MarketSystem calm;
  const float calm_spread = relative_spread(calm, kGood);
  REQUIRE(close(calm_spread, 2.0f * market::kHalfSpread, 1e-5f));

  MarketSystem shaken;
  shaken.set_daily_noise(0.2f);
  for (int day = 0; day < 12; ++day) {
    shaken.update_daily();
  }
  REQUIRE(shaken.volatility(kGood, market::kVolatilityDays) > 0.0f);

  const float wide_spread = relative_spread(shaken, kGood);
  REQUIRE(wide_spread > calm_spread);
  // Расширение ограничено kMaxSpreadFactor.
  REQUIRE(wide_spread <= 2.0f * market::kHalfSpread * market::kMaxSpreadFactor + 1e-4f);

  // Арбитража по-прежнему нет: ask не ниже bid при любой репутации.
  for (float reputation = -1.0f; reputation <= 1.0f; reputation += 0.5f) {
    REQUIRE(shaken.ask(kGood, reputation) >= shaken.bid(kGood, reputation));
  }

  // Сделка на волатильном рынке дороже покупки на спокойном с тем же уровнем
  // цены: спред реально влияет на стоимость, а не только на котировку.
  MarketSystem calm_twin;
  calm_twin.set_price(kGood, shaken.price(kGood));
  REQUIRE(shaken.ask(kGood, 0.0f) > calm_twin.ask(kGood, 0.0f));
  REQUIRE(shaken.bid(kGood, 0.0f) < calm_twin.bid(kGood, 0.0f));
}

TEST_CASE("economy_market: analytics are read-only", "[economy_market]") {
  constexpr GoodCategory kGood = GoodCategory::Medicine;

  MarketSystem market;
  market.set_daily_noise(0.15f);
  for (int day = 0; day < 6; ++day) {
    market.update_daily();
  }
  const float price = market.price(kGood);
  const float supply = market.supply(kGood);
  const float demand = market.demand(kGood);
  const double volume = market.volume(kGood);

  (void)market.moving_average(kGood, market::kVolatilityDays);
  (void)market.volatility(kGood, market::kVolatilityDays);
  (void)market.ask(kGood, 0.3f);
  (void)market.bid(kGood, 0.3f);

  REQUIRE(market.price(kGood) == price);
  REQUIRE(market.supply(kGood) == supply);
  REQUIRE(market.demand(kGood) == demand);
  REQUIRE(market.volume(kGood) == volume);
}
