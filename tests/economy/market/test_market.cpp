// tests/economy/market/test_market.cpp — тесты задачи M8-MARKET-01.
//
// Зона: tests/economy/market/** (AGENTS.md §2).
//
// Покрытие:
//   * цена растёт при дефиците (demand >> supply) и падает при избытке;
//   * покупка уменьшает supply, продажа увеличивает;
//   * репутация двигает ask/bid в пользу игрока, ask >= bid (нет арбитража);
//   * регион / война / дефицит / сезон двигают цену в ожидаемую сторону;
//   * совместимость с контрактным Market (write/read);
//   * контракты: прогресс, дедлайн, выдача награды, стабильные id;
//   * 100 товаров × 365 дней укладываются в бюджет (5 мс/день Release,
//     10 мс/день Debug);
//   * повторное создание/удаление систем (RAII; утечки ловит ASan-сборка).
//
// Бюджеты — docs/PERFORMANCE.md §2 (мир и фракции: 0,5 мс раз в игровой день;
// здесь берём мягкий запас на Debug).

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "contract_system.hpp"
#include "market.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace market = nd::market;
using market::ContractSystem;
using market::GoodCategory;
using market::MarketSystem;

namespace {

using Clock = std::chrono::steady_clock;

bool close(float a, float b, float tolerance = 1e-3f) {
  const float diff = a - b;
  return diff <= tolerance && diff >= -tolerance;
}

double millis(Clock::duration duration) {
  return std::chrono::duration<double, std::milli>(duration).count();
}

// Общий сценарий: ratio demand/supply = 1, чтобы модификатор был единственным
// фактором изменения цены.
void set_balanced(MarketSystem& m, GoodCategory good, float units) {
  m.set_supply(good, units);
  m.set_demand(good, units);
}

} // namespace

TEST_CASE("economy_market: price rises on deficit and falls on surplus", "[economy_market]") {
  constexpr GoodCategory kGood = GoodCategory::Grain;

  MarketSystem deficit;
  const float base = deficit.price(kGood);
  deficit.set_supply(kGood, 1.0f);
  deficit.set_demand(kGood, 1000.0f);
  deficit.update_daily();
  REQUIRE(deficit.price(kGood) > base);

  MarketSystem surplus;
  const float base2 = surplus.price(kGood);
  surplus.set_supply(kGood, 1000.0f);
  surplus.set_demand(kGood, 1.0f);
  surplus.update_daily();
  REQUIRE(surplus.price(kGood) < base2);

  // Несколько дней подряд дефицит продолжает давить цену вверх.
  const float after_one = deficit.price(kGood);
  deficit.update_daily();
  REQUIRE(deficit.price(kGood) > after_one);
}

TEST_CASE("economy_market: buying lowers supply, selling raises it", "[economy_market]") {
  constexpr GoodCategory kGood = GoodCategory::Ore;

  MarketSystem market;
  const float before = market.supply(kGood);

  const MarketSystem::TradeResult bought = market.buy(kGood, 10.0f, 0.0f);
  REQUIRE(bought.ok);
  REQUIRE(close(bought.units, 10.0f));
  REQUIRE(bought.value > 0.0f);
  REQUIRE(close(market.supply(kGood), before - 10.0f));

  const float after_buy = market.supply(kGood);
  const MarketSystem::TradeResult sold = market.sell(kGood, 25.0f, 0.0f);
  REQUIRE(sold.ok);
  REQUIRE(close(sold.units, 25.0f));
  REQUIRE(sold.value > 0.0f);
  REQUIRE(close(market.supply(kGood), after_buy + 25.0f));

  // Купить больше, чем есть, нельзя: забирается ровно доступное, без ухода в 0.
  MarketSystem thin;
  thin.set_supply(kGood, 3.0f);
  const MarketSystem::TradeResult limited = thin.buy(kGood, 100.0f, 0.0f);
  REQUIRE(limited.ok);
  REQUIRE(close(limited.units, 3.0f));
  REQUIRE(close(thin.supply(kGood), 0.0f));

  const MarketSystem::TradeResult empty = thin.buy(kGood, 1.0f, 0.0f);
  REQUIRE_FALSE(empty.ok);
  REQUIRE_FALSE(thin.buy(kGood, -5.0f, 0.0f).ok);
  REQUIRE_FALSE(thin.sell(kGood, 0.0f, 0.0f).ok);
}

TEST_CASE("economy_market: reputation changes the price the player gets", "[economy_market]") {
  constexpr GoodCategory kGood = GoodCategory::Medicine;
  MarketSystem market;

  const float ask_bad = market.ask(kGood, -1.0f);
  const float ask_neutral = market.ask(kGood, 0.0f);
  const float ask_good = market.ask(kGood, 1.0f);
  REQUIRE(ask_good < ask_neutral);
  REQUIRE(ask_neutral < ask_bad);

  const float bid_bad = market.bid(kGood, -1.0f);
  const float bid_neutral = market.bid(kGood, 0.0f);
  const float bid_good = market.bid(kGood, 1.0f);
  REQUIRE(bid_good > bid_neutral);
  REQUIRE(bid_neutral > bid_bad);

  // Спред сохраняется при любой репутации: арбитража «купил дёшево — продал
  // дорого на том же рынке» нет.
  REQUIRE(ask_good >= bid_good);
  REQUIRE(ask_neutral >= bid_neutral);
  REQUIRE(ask_bad >= bid_bad);

  // Репутация реально меняет стоимость сделки, а не только котировку.
  MarketSystem a;
  MarketSystem b;
  const float cost_good = a.buy(kGood, 5.0f, 1.0f).value;
  const float cost_bad = b.buy(kGood, 5.0f, -1.0f).value;
  REQUIRE(cost_good < cost_bad);

  MarketSystem c;
  MarketSystem d;
  const float revenue_good = c.sell(kGood, 5.0f, 1.0f).value;
  const float revenue_bad = d.sell(kGood, 5.0f, -1.0f).value;
  REQUIRE(revenue_good > revenue_bad);
}

TEST_CASE("economy_market: regional, war, deficit and season move prices", "[economy_market]") {
  constexpr GoodCategory kGood = GoodCategory::Grain;

  MarketSystem cheap;
  MarketSystem pricey;
  set_balanced(cheap, kGood, 100.0f);
  set_balanced(pricey, kGood, 100.0f);
  pricey.set_regional_all(2.0f);
  cheap.update_daily();
  pricey.update_daily();
  REQUIRE(pricey.price(kGood) > cheap.price(kGood));

  MarketSystem peace;
  MarketSystem war;
  set_balanced(peace, kGood, 100.0f);
  set_balanced(war, kGood, 100.0f);
  war.set_war(1.0f);
  peace.update_daily();
  war.update_daily();
  REQUIRE(war.price(kGood) > peace.price(kGood));

  MarketSystem calm;
  MarketSystem shortage;
  set_balanced(calm, kGood, 100.0f);
  set_balanced(shortage, kGood, 100.0f);
  shortage.set_deficit(1.0f);
  calm.update_daily();
  shortage.update_daily();
  REQUIRE(shortage.price(kGood) > calm.price(kGood));

  MarketSystem summer;
  MarketSystem winter;
  set_balanced(summer, kGood, 100.0f);
  set_balanced(winter, kGood, 100.0f);
  summer.set_season(market::Season::Summer); // зерно дешевле
  winter.set_season(market::Season::Winter); // зерно дороже
  summer.update_daily();
  winter.update_daily();
  REQUIRE(winter.price(kGood) > summer.price(kGood));
}

TEST_CASE("economy_market: contract Market arrays round-trip", "[economy_market]") {
  constexpr GoodCategory kGood = GoodCategory::Ore;
  MarketSystem market;
  market.set_supply(kGood, 123.0f);
  market.set_demand(kGood, 456.0f);
  market.set_price(kGood, 7.5f);

  nd::Market snapshot;
  market.write_market(snapshot);
  const std::size_t slot = MarketSystem::index(kGood);
  REQUIRE(close(snapshot.price[slot], 7.5f));
  REQUIRE(close(snapshot.supply[slot], 123.0f));
  REQUIRE(close(snapshot.demand[slot], 456.0f));

  MarketSystem restored;
  restored.read_market(snapshot);
  REQUIRE(close(restored.price(kGood), 7.5f));
  REQUIRE(close(restored.supply(kGood), 123.0f));
  REQUIRE(close(restored.demand(kGood), 456.0f));
}

TEST_CASE("economy_market: contracts progress, expire and pay out once", "[economy_market]") {
  ContractSystem contracts;

  nd::Contract delivery;
  delivery.kind = nd::ContractKind::Delivery;
  delivery.faction = 3;
  delivery.reward.def = 1;
  delivery.reward.count = 5;
  delivery.deadline = 100;

  const ContractSystem::Id id = contracts.add(delivery, 50);
  REQUIRE(id == 1);
  REQUIRE(contracts.count() == 1);
  REQUIRE(contracts.get(id) != nullptr);
  REQUIRE(contracts.required(id) == 50);
  REQUIRE_FALSE(contracts.complete(id));

  REQUIRE_FALSE(contracts.advance(id, 25)); // 25 < 50
  REQUIRE(contracts.get(id)->progress == 25);
  REQUIRE(contracts.advance(id, 25)); // ровно 50
  REQUIRE(contracts.complete(id));
  REQUIRE(contracts.get(id)->progress == 50);
  REQUIRE(contracts.advance(id, 999)); // клэмпится в required
  REQUIRE(contracts.get(id)->progress == 50);

  REQUIRE_FALSE(contracts.expired(id, 99));
  REQUIRE(contracts.expired(id, 100)); // now >= deadline
  REQUIRE(contracts.claimable(id, 99));
  REQUIRE_FALSE(contracts.claimable(id, 100));

  REQUIRE(contracts.claim(id, 99));
  REQUIRE(contracts.claimed(id));
  REQUIRE_FALSE(contracts.claim(id, 99)); // награда второй раз не выдаётся
  REQUIRE_FALSE(contracts.claimable(id, 99));

  // Закупка и охрана тоже поддержаны базово.
  nd::Contract purchase;
  purchase.kind = nd::ContractKind::Purchase;
  purchase.deadline = 0; // без срока
  const ContractSystem::Id pid = contracts.add(purchase, 5);
  REQUIRE(pid == 2);
  REQUIRE(contracts.advance(pid, 10));
  REQUIRE(contracts.get(pid)->progress == 5);
  REQUIRE_FALSE(contracts.expired(pid, 1000000)); // deadline 0 не истекает

  nd::Contract escort;
  escort.kind = nd::ContractKind::Escort;
  escort.deadline = 500;
  const ContractSystem::Id eid = contracts.add(escort, 3);
  REQUIRE_FALSE(contracts.advance(eid, 1)); // 1 < 3 — ещё не выполнен
  REQUIRE(contracts.get(eid)->progress == 1);
  REQUIRE(contracts.active_count(0) == 2); // delivery выдан, purchase/escort активны

  REQUIRE(contracts.get(0) == nullptr);
  REQUIRE_FALSE(contracts.advance(0, 1));
  REQUIRE_FALSE(contracts.advance(999, 1));
}

TEST_CASE("economy_market: 100 goods x 365 days fit the daily budget", "[economy_market]") {
  constexpr std::size_t kGoods = 100;
  constexpr int kDays = 365;

  MarketSystem market(0, kGoods);
  REQUIRE(market.good_count() == kGoods);

  for (int day = 0; day < 10; ++day) { // прогрев вне выборки
    market.update_daily();
  }

  const Clock::time_point start = Clock::now();
  for (int day = 0; day < kDays; ++day) {
    market.update_daily();
  }
  const double total_ms = millis(Clock::now() - start);
  const double per_day_ms = total_ms / static_cast<double>(kDays);
  std::printf("economy_market: 100 goods, %.4f ms/day (total %.3f ms / %d days)\n", per_day_ms,
              total_ms, kDays);

#if defined(NDEBUG)
  constexpr double kBudgetMsPerDay = 5.0;
#else
  constexpr double kBudgetMsPerDay = 10.0; // Debug: без оптимизаций
#endif
  REQUIRE(per_day_ms < kBudgetMsPerDay);
}

TEST_CASE("economy_market: repeated construction releases state (RAII)", "[economy_market]") {
  for (int i = 0; i < 1000; ++i) {
    MarketSystem market(static_cast<std::uint16_t>(i % 7), 100);
    market.set_war(0.5f);
    market.update_daily();

    ContractSystem contracts;
    nd::Contract contract;
    contract.deadline = static_cast<std::uint32_t>(i + 1);
    const ContractSystem::Id id = contracts.add(contract, 4);
    contracts.advance(id, 2);
    contracts.advance(id, 2);
    contracts.claim(id, static_cast<nd::Tick>(i));
  }
  REQUIRE(true);
}
