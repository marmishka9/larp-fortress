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
//   * рынок без истории торгуется с базовым kHalfSpread — прежнее поведение;
//   * M47-ECON-MARKET-01: на пороге vol >= (kMaxSpreadFactor-1)/gain множитель
//     полуспреда равен ровно kMaxSpreadFactor (при vol=0 — 1.0), ask >= bid при
//     любой репутации; kMaxVolatility — только clamp возврата volatility(), не
//     второй предел спреда; 40-дневное переполнение кольца kHistoryDays=30.

#include <array>
#include <cmath>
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

// Множитель полуспреда из наблюдаемых котировок: spread / (2 * kHalfSpread).
float spread_multiplier(const MarketSystem& market, GoodCategory good) {
  return relative_spread(market, good) / (2.0f * market::kHalfSpread);
}

// Записывает в историю товара ровно заданную цену закрытия дня. Для Ore
// (base 3.0, elasticity 0.5, season_bias 0) при smoothing=1 цена за день равна
// target = base * pressure; pressure подбирается через demand/supply.
void push_close(MarketSystem& market, GoodCategory good, float desired, float base,
                float elasticity) {
  constexpr float kSupply = 100.0f;
  const float pressure = desired / base;
  const float ratio = 1.0f + (pressure - 1.0f) / elasticity;
  market.set_supply(good, kSupply);
  market.set_demand(good, (kSupply + market::kSupplyEpsilon) * ratio);
  market.update_daily();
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

TEST_CASE("economy_market: history_ring_wraps_40_days", "[economy_market]") {
  // M47-ECON-LATE: 40 записанных дней переполняют кольцо kHistoryDays = 30;
  // среднее/vol по kVolatilityDays = 14 свежим точкам считаются по последним
  // 14 дням (26..39), а не по первым, и по 30 свежим — по дням 10..39.
  constexpr GoodCategory kGood = GoodCategory::Ore; // season_bias 0, base 3.0
  constexpr int kDays = 40;
  constexpr float kBase = 3.0f;
  constexpr float kElasticity = 0.5f; // GoodCategory::Ore
  constexpr float kSupply = 100.0f;

  MarketSystem market;
  market.set_smoothing(kGood, 1.0f); // цена закрытия дня == target
  std::array<float, kDays> series{};
  for (int day = 0; day < kDays; ++day) {
    const float desired = 2.0f + 0.35f * static_cast<float>((day * 7) % 11);
    series[static_cast<std::size_t>(day)] = desired;
    // target = unit_scale * (1 + elasticity * (demand/(supply+eps) - 1));
    // unit_scale = base_price (весна, war=0, deficit=0, regional=1).
    const float pressure = desired / kBase;
    const float ratio = 1.0f + (pressure - 1.0f) / kElasticity;
    market.set_supply(kGood, kSupply);
    market.set_demand(kGood, (kSupply + market::kSupplyEpsilon) * ratio);
    market.update_daily();

    std::array<float, 1> latest{};
    REQUIRE(market.history(kGood, latest.data(), latest.size()) == 1u);
    REQUIRE(close(latest[0], desired, 2e-3f)); // ряд известен и записан как задан
  }

  std::array<float, market::kHistoryDays> history{};
  REQUIRE(market.history(kGood, history.data(), history.size()) == market::kHistoryDays);
  REQUIRE(close(history[0], series[39], 2e-3f));                        // свежая — день 39
  REQUIRE(close(history[market::kHistoryDays - 1], series[10], 2e-3f)); // старая — день 10

  // Ручной расчёт по известному ряду: последние 14 дней (26..39).
  double sum14 = 0.0;
  for (int i = 0; i < 14; ++i) {
    sum14 += static_cast<double>(series[26 + i]);
  }
  const double mean14 = sum14 / 14.0;
  double variance14 = 0.0;
  for (int i = 0; i < 14; ++i) {
    const double delta = static_cast<double>(series[26 + i]) - mean14;
    variance14 += delta * delta;
  }
  variance14 /= 14.0;
  const double cv14 = std::sqrt(variance14) / mean14;
  REQUIRE(mean14 > 0.0);
  REQUIRE(cv14 > 0.0);
  REQUIRE(cv14 < static_cast<double>(market::kMaxVolatility)); // не упираемся в clamp
  REQUIRE(close(market.moving_average(kGood, market::kVolatilityDays), static_cast<float>(mean14),
                2e-3f));
  REQUIRE(
      close(market.volatility(kGood, market::kVolatilityDays), static_cast<float>(cv14), 3e-3f));

  // 30-дневное окно после переполнения — дни 10..39.
  double sum30 = 0.0;
  for (int i = 0; i < static_cast<int>(market::kHistoryDays); ++i) {
    sum30 += static_cast<double>(series[kDays - static_cast<int>(market::kHistoryDays) + i]);
  }
  const double mean30 = sum30 / static_cast<double>(market::kHistoryDays);
  double variance30 = 0.0;
  for (int i = 0; i < static_cast<int>(market::kHistoryDays); ++i) {
    const double delta =
        static_cast<double>(series[kDays - static_cast<int>(market::kHistoryDays) + i]) - mean30;
    variance30 += delta * delta;
  }
  variance30 /= static_cast<double>(market::kHistoryDays);
  const double cv30 = std::sqrt(variance30) / mean30;
  REQUIRE(cv30 > 0.0);
  REQUIRE(cv30 < static_cast<double>(market::kMaxVolatility));
  REQUIRE(
      close(market.moving_average(kGood, market::kHistoryDays), static_cast<float>(mean30), 2e-3f));
  REQUIRE(close(market.volatility(kGood, market::kHistoryDays), static_cast<float>(cv30), 3e-3f));
}

TEST_CASE("economy_market: half_spread multiplier saturates exactly at kMaxSpreadFactor",
          "[economy_market]") {
  // M47-ECON-MARKET-01 (§7.2): при vol >= (kMaxSpreadFactor-1)/kVolatilitySpreadGain
  // множитель полуспреда равен ровно kMaxSpreadFactor; при vol=0 — 1.0;
  // ask >= bid при любой репутации [-1, 1].
  constexpr GoodCategory kGood = GoodCategory::Ore; // base 3.0, elasticity 0.5
  constexpr int kWindow = 14;                       // == kVolatilityDays
  constexpr float kBase = 3.0f;
  constexpr float kElasticity = 0.5f;
  constexpr float kCapVol = (market::kMaxSpreadFactor - 1.0f) / market::kVolatilitySpreadGain;

  // Пустая история: vol=0 -> базовый множитель ровно 1.0.
  MarketSystem calm;
  REQUIRE(calm.volatility(kGood, market::kVolatilityDays) == 0.0f);
  REQUIRE(close(spread_multiplier(calm, kGood), 1.0f, 1e-5f));
  REQUIRE(close(relative_spread(calm, kGood), 2.0f * market::kHalfSpread, 1e-5f));

  // Известный ряд с CV выше порога: чередование 1.5 и 8.0.
  MarketSystem capped;
  capped.set_smoothing(kGood, 1.0f); // цена закрытия дня == target
  for (int day = 0; day < kWindow; ++day) {
    push_close(capped, kGood, (day % 2 == 0) ? 1.5f : 8.0f, kBase, kElasticity);
  }

  std::array<float, market::kVolatilityDays> history{};
  REQUIRE(capped.history(kGood, history.data(), history.size()) == history.size());
  double sum = 0.0;
  for (float price : history) {
    sum += static_cast<double>(price);
  }
  const double mean = sum / static_cast<double>(history.size());
  double variance = 0.0;
  for (float price : history) {
    const double delta = static_cast<double>(price) - mean;
    variance += delta * delta;
  }
  variance /= static_cast<double>(history.size());
  const double cv = std::sqrt(variance) / mean;
  REQUIRE(cv >= static_cast<double>(kCapVol));
  REQUIRE(cv < static_cast<double>(market::kMaxVolatility)); // ещё не clamp, а уже спред-кап
  REQUIRE(close(capped.volatility(kGood, market::kVolatilityDays), static_cast<float>(cv), 3e-3f));

  // Множитель полуспреда — ровно kMaxSpreadFactor (не 1 + gain*vol > cap).
  REQUIRE(close(spread_multiplier(capped, kGood), market::kMaxSpreadFactor, 1e-4f));
  REQUIRE(close(relative_spread(capped, kGood),
                2.0f * market::kHalfSpread * market::kMaxSpreadFactor, 1e-4f));

  // Арбитража нет: ask >= bid при любой репутации [-1, 1], включая края.
  for (int step = -4; step <= 4; ++step) {
    const float reputation = 0.25f * static_cast<float>(step);
    REQUIRE(capped.ask(kGood, reputation) >= capped.bid(kGood, reputation));
    REQUIRE(capped.ask(kGood, reputation) > 0.0f);
    REQUIRE(capped.bid(kGood, reputation) > 0.0f);
  }
  REQUIRE(capped.ask(kGood, -1.0f) >= capped.bid(kGood, -1.0f));
  REQUIRE(capped.ask(kGood, 1.0f) >= capped.bid(kGood, 1.0f));
}

TEST_CASE("economy_market: kMaxVolatility is a display clamp, not a second spread cap",
          "[economy_market]") {
  // M47-ECON-MARKET-01 (§7.2): kMaxVolatility ограничивает только возврат
  // volatility() (отображение/защита от вырожденного CV). Спред уже упирается
  // в единственный предел kMaxSpreadFactor при vol ≈ 0.667 и на дальнейший
  // рост CV не реагирует.
  constexpr GoodCategory kGood = GoodCategory::Ore;
  constexpr int kWindow = 14;
  constexpr float kBase = 3.0f;
  constexpr float kElasticity = 0.5f;

  MarketSystem extreme;
  extreme.set_smoothing(kGood, 1.0f);
  for (int day = 0; day < kWindow - 1; ++day) {
    push_close(extreme, kGood, 1.5f, kBase, kElasticity);
  }
  push_close(extreme, kGood, 59.0f, kBase, kElasticity); // последний день — шок

  std::array<float, market::kVolatilityDays> history{};
  REQUIRE(extreme.history(kGood, history.data(), history.size()) == history.size());
  double sum = 0.0;
  for (float price : history) {
    sum += static_cast<double>(price);
  }
  const double mean = sum / static_cast<double>(history.size());
  double variance = 0.0;
  for (float price : history) {
    const double delta = static_cast<double>(price) - mean;
    variance += delta * delta;
  }
  variance /= static_cast<double>(history.size());
  const double cv = std::sqrt(variance) / mean;
  REQUIRE(cv > static_cast<double>(market::kMaxVolatility)); // сырой CV выше потолка

  // Возврат зажат ровно в kMaxVolatility...
  REQUIRE(extreme.volatility(kGood, market::kVolatilityDays) == market::kMaxVolatility);
  // ...но спред всё равно у своего единственного предела kMaxSpreadFactor,
  // а не шире из-за kMaxVolatility.
  REQUIRE(close(spread_multiplier(extreme, kGood), market::kMaxSpreadFactor, 1e-4f));
  REQUIRE(relative_spread(extreme, kGood) <=
          2.0f * market::kHalfSpread * market::kMaxSpreadFactor + 1e-5f);
  REQUIRE(extreme.ask(kGood, 0.0f) >= extreme.bid(kGood, 0.0f));
}
