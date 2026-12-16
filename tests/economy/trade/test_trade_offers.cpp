// tests/economy/trade/test_trade_offers.cpp — тесты задачи M47-ECON-TRADE-01.
//
// Зона: tests/economy/trade/** (AGENTS.md §2).
//
// Покрытие (docs/design/m47-trade-market.md §7.1, D-014):
//   * TradeContract: accepted=true, declined=false, negotiated=false по умолчанию;
//   * accept_contract: offer -> accepted, deadline = now + deadline_days * 1200,
//     false для accepted/declined/completed/claimed/failed/expired, санитизация
//     срока (negotiated вычитает negotiate_deadline_penalty_days, пол 0,
//     насыщение Tick);
//   * decline_contract: open offer -> declined без репутации и ContractFailed,
//     повторный false, принятые/завершённые/полученные не отменяются;
//   * истечение неакцептированного оффера в advance_day -> declined без штрафа
//     и события; accepted-контракт по дедлайну падает как раньше;
//   * negotiate_contract: ровно один раз, reward.count = min(255,
//     ceil(count * (1 + negotiate_reward_bonus))), репутация −cost,
//     negotiated=true; повторный/принятый/отклонённый -> false без изменений;
//   * robbery_chance_for(kind, guard, cargo_units) совпадает с
//     robbery_chance(caravan) на всех профилях; guard >= guard_required -> 0;
//     cargo_units=0 — базовый шанс; capacity — множитель (1+cargo_risk_weight);
//     NaN/отрицательные санитизируются в 0; загрузка сверх capacity — 1;
//   * delay_caravan не трогает не-EnRoute караван и late_days.

#include <cmath>
#include <cstdint>
#include <limits>

#include "trade.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace trade = nd::trade;

using trade::CaravanKind;
using trade::CaravanStatus;
using trade::TradeContract;
using trade::TradeEventKind;
using trade::TradeRoute;
using trade::TradeSystem;

namespace {

bool close(float a, float b, float tolerance = 1e-3f) {
  const float diff = a - b;
  return diff <= tolerance && diff >= -tolerance;
}

nd::ItemStack make_stack(nd::DefId def, std::uint8_t count) {
  nd::ItemStack stack;
  stack.def = def;
  stack.count = count;
  return stack;
}

TradeRoute make_route(std::uint32_t distance) {
  TradeRoute route;
  route.origin_post = 1;
  route.destination_post = 2;
  route.distance = distance;
  return route;
}

bool has_event(const TradeSystem& system, TradeEventKind kind) {
  for (const trade::TradeEvent& event : system.events()) {
    if (event.kind == kind) {
      return true;
    }
  }
  return false;
}

// Открытый оффер: accepted=false; deadline — срок жизни предложения (0 — без
// истечения). Награда/товар для тестов не важны, кроме count.
std::uint32_t add_offer(TradeSystem& system, nd::FactionId faction, std::uint8_t count,
                        nd::Tick deadline) {
  TradeContract offer;
  offer.kind = nd::ContractKind::Delivery;
  offer.faction = faction;
  offer.accepted = false;
  offer.required = 4;
  offer.reward.def = 3;
  offer.reward.count = count;
  offer.deadline = deadline;
  return system.add_contract(offer);
}

// Караван игрока для delay_caravan: привязан к Escort-контракту той же фракции.
bool link_escort_contract(TradeSystem& system, std::uint32_t caravan_id, nd::FactionId faction) {
  TradeContract contract;
  contract.kind = nd::ContractKind::Escort;
  contract.faction = faction;
  contract.required = 1;
  const std::uint32_t contract_id = system.add_contract(contract);
  return system.link_contract(caravan_id, contract_id);
}

} // namespace

TEST_CASE("economy_trade: TradeContract offer flags default to accepted", "[economy_trade]") {
  const TradeContract contract;
  REQUIRE(contract.accepted);
  REQUIRE_FALSE(contract.declined);
  REQUIRE_FALSE(contract.negotiated);

  // Контракт по умолчанию ведёт себя как раньше (M8): прогресс и выполнение.
  TradeSystem system(TradeSystem::Config{0.0f, 0.95f});
  TradeContract purchase;
  purchase.kind = nd::ContractKind::Purchase;
  purchase.faction = 9;
  purchase.required = 2;
  const std::uint32_t id = system.add_contract(purchase);
  REQUIRE(system.contract(id)->accepted);
  REQUIRE_FALSE(system.contract(id)->declined);
  REQUIRE_FALSE(system.contract(id)->negotiated);
  REQUIRE(system.advance_progress(id, 2));
  REQUIRE(system.contract(id)->completed);
}

TEST_CASE("economy_trade: accept_contract accepts open offer with sanitized deadline",
          "[economy_trade]") {
  TradeSystem system(TradeSystem::Config{0.0f, 0.95f});

  const std::uint32_t offer = add_offer(system, 1, 4, 100000);
  REQUIRE_FALSE(system.contract(offer)->accepted);
  REQUIRE(system.accept_contract(offer, 1000, 4));
  REQUIRE(system.contract(offer)->accepted);
  REQUIRE(system.contract(offer)->deadline == 1000u + 4u * 1200u);
  REQUIRE_FALSE(system.contract(offer)->declined);

  // Повторное принятие — false, срок не меняется; decline принятый не отменяет.
  REQUIRE_FALSE(system.accept_contract(offer, 2000, 4));
  REQUIRE(system.contract(offer)->deadline == 1000u + 4u * 1200u);
  REQUIRE_FALSE(system.decline_contract(offer));
  REQUIRE_FALSE(system.contract(offer)->declined);

  // negotiated вычитает negotiate_deadline_penalty_days (по умолчанию 1).
  const std::uint32_t bargained = add_offer(system, 2, 4, 100000);
  REQUIRE(system.negotiate_contract(bargained));
  REQUIRE(system.accept_contract(bargained, 2000, 4));
  REQUIRE(system.contract(bargained)->deadline == 2000u + 3u * 1200u);

  // Минимум 0 дней: 0 - 1 -> 0, deadline == now.
  const std::uint32_t zero_days = add_offer(system, 2, 4, 100000);
  REQUIRE(system.negotiate_contract(zero_days));
  REQUIRE(system.accept_contract(zero_days, 3000, 0));
  REQUIRE(system.contract(zero_days)->deadline == 3000u);

  // Санитизация огромного deadline_days: без переполнения Tick.
  const std::uint32_t max_days = std::numeric_limits<std::uint32_t>::max();
  const std::uint32_t huge = add_offer(system, 3, 4, 100000);
  REQUIRE(system.accept_contract(huge, 0, max_days));
  REQUIRE(system.contract(huge)->deadline ==
          static_cast<nd::Tick>(max_days) * trade::kTradeTicksPerDay);

  // Истёкший оффер: false, состояние не меняется.
  const std::uint32_t expired = add_offer(system, 4, 4, 100);
  REQUIRE_FALSE(system.accept_contract(expired, 100, 4));
  REQUIRE_FALSE(system.contract(expired)->accepted);
  REQUIRE(system.contract(expired)->deadline == 100u);

  // Отклонённый оффер принять нельзя.
  const std::uint32_t declined = add_offer(system, 5, 4, 100000);
  REQUIRE(system.decline_contract(declined));
  REQUIRE_FALSE(system.accept_contract(declined, 1000, 4));
  REQUIRE_FALSE(system.contract(declined)->accepted);

  // Завершённый / полученный контракт принять нельзя.
  TradeContract done;
  done.kind = nd::ContractKind::Purchase;
  done.faction = 6;
  done.required = 1;
  const std::uint32_t done_id = system.add_contract(done);
  REQUIRE(system.advance_progress(done_id, 1));
  REQUIRE_FALSE(system.accept_contract(done_id, 1000, 4));

  TradeContract claimed;
  claimed.kind = nd::ContractKind::Purchase;
  claimed.faction = 6;
  claimed.required = 1;
  const std::uint32_t claimed_id = system.add_contract(claimed);
  REQUIRE(system.advance_progress(claimed_id, 1));
  REQUIRE(system.claim(claimed_id));
  REQUIRE_FALSE(system.accept_contract(claimed_id, 1000, 4));

  // Проваленный контракт принять нельзя.
  TradeContract failed;
  failed.kind = nd::ContractKind::Purchase;
  failed.faction = 7;
  failed.required = 5;
  failed.deadline = 50;
  const std::uint32_t failed_id = system.add_contract(failed);
  system.advance_day(50);
  REQUIRE(system.contract(failed_id)->failed);
  REQUIRE_FALSE(system.accept_contract(failed_id, 100, 4));
  REQUIRE(system.contract(failed_id)->deadline == 50u);
}

TEST_CASE("economy_trade: decline_contract and expired offers do not penalize", "[economy_trade]") {
  TradeSystem system(TradeSystem::Config{0.0f, 0.95f});
  system.set_reputation(2, 0.30f);

  const std::uint32_t offer = add_offer(system, 2, 4, 100000);
  REQUIRE(system.decline_contract(offer));
  REQUIRE(system.contract(offer)->declined);
  REQUIRE_FALSE(system.contract(offer)->accepted);
  REQUIRE_FALSE(system.contract(offer)->failed);
  REQUIRE(close(system.reputation(2), 0.30f));
  REQUIRE_FALSE(has_event(system, TradeEventKind::ContractFailed));

  // Повторный отказ — false; declined-оффер не падает по дедлайну.
  REQUIRE_FALSE(system.decline_contract(offer));
  system.advance_day(200000);
  REQUIRE(system.contract(offer)->declined);
  REQUIRE_FALSE(system.contract(offer)->failed);
  REQUIRE(close(system.reputation(2), 0.30f));
  REQUIRE_FALSE(has_event(system, TradeEventKind::ContractFailed));

  // Принятый контракт не отменяется.
  const std::uint32_t accepted_offer = add_offer(system, 3, 4, 100000);
  REQUIRE(system.accept_contract(accepted_offer, 1000, 4));
  REQUIRE_FALSE(system.decline_contract(accepted_offer));
  REQUIRE_FALSE(system.contract(accepted_offer)->declined);
  REQUIRE(system.contract(accepted_offer)->accepted);

  // Завершённый/полученный не отменяются.
  TradeContract done;
  done.kind = nd::ContractKind::Purchase;
  done.faction = 4;
  done.required = 1;
  const std::uint32_t done_id = system.add_contract(done);
  REQUIRE(system.advance_progress(done_id, 1));
  REQUIRE_FALSE(system.decline_contract(done_id));
  REQUIRE(system.contract(done_id)->completed);
  REQUIRE(system.claim(done_id));
  REQUIRE_FALSE(system.decline_contract(done_id));
  REQUIRE(system.contract(done_id)->claimed);

  // Неакцептированный оффер по дедлайну помечается declined без штрафа/события.
  TradeSystem expiry(TradeSystem::Config{0.0f, 0.95f});
  expiry.set_reputation(5, 0.20f);
  const std::uint32_t expiring = add_offer(expiry, 5, 4, 2000);
  expiry.advance_day(1999);
  REQUIRE_FALSE(expiry.contract(expiring)->declined);
  expiry.advance_day(2000);
  REQUIRE(expiry.contract(expiring)->declined);
  REQUIRE_FALSE(expiry.contract(expiring)->accepted);
  REQUIRE_FALSE(expiry.contract(expiring)->failed);
  REQUIRE(close(expiry.reputation(5), 0.20f));
  REQUIRE_FALSE(has_event(expiry, TradeEventKind::ContractFailed));

  // Accepted-контракт по дедлайну по-прежнему падает со штрафом и событием.
  TradeContract accepted;
  accepted.kind = nd::ContractKind::Purchase;
  accepted.faction = 6;
  accepted.required = 5;
  accepted.deadline = 2000;
  accepted.penalty_reputation = 0.20f;
  const std::uint32_t accepted_id = expiry.add_contract(accepted);
  expiry.advance_day(2000);
  REQUIRE(expiry.contract(accepted_id)->failed);
  REQUIRE_FALSE(expiry.contract(accepted_id)->declined);
  REQUIRE(close(expiry.reputation(6), -0.20f));
  REQUIRE(has_event(expiry, TradeEventKind::ContractFailed));
}

TEST_CASE("economy_trade: negotiate_contract boosts reward once and costs reputation",
          "[economy_trade]") {
  TradeSystem system(TradeSystem::Config{0.0f, 0.95f});

  const std::uint32_t offer = add_offer(system, 4, 4, 100000);
  REQUIRE(system.negotiate_contract(offer));
  REQUIRE(system.contract(offer)->negotiated);
  REQUIRE(system.contract(offer)->reward.count == 5); // ceil(4 * 1.25)
  REQUIRE(close(system.reputation(4), -0.02f));

  // Повторный торг — false без изменения награды и репутации.
  REQUIRE_FALSE(system.negotiate_contract(offer));
  REQUIRE(system.contract(offer)->reward.count == 5);
  REQUIRE(close(system.reputation(4), -0.02f));

  // Принятие после торга сокращает срок на 1 день.
  REQUIRE(system.accept_contract(offer, 1000, 4));
  REQUIRE(system.contract(offer)->deadline == 1000u + 3u * 1200u);

  // ceil(3 * 1.25) = 4; кап 255.
  const std::uint32_t ceil_offer = add_offer(system, 5, 3, 100000);
  REQUIRE(system.negotiate_contract(ceil_offer));
  REQUIRE(system.contract(ceil_offer)->reward.count == 4);
  const std::uint32_t cap_offer = add_offer(system, 5, 250, 100000);
  REQUIRE(system.negotiate_contract(cap_offer));
  REQUIRE(system.contract(cap_offer)->reward.count == 255);

  // Принятый контракт торговать нельзя.
  TradeContract accepted;
  accepted.kind = nd::ContractKind::Purchase;
  accepted.faction = 6;
  accepted.required = 1;
  accepted.reward.count = 4;
  const std::uint32_t accepted_id = system.add_contract(accepted);
  REQUIRE_FALSE(system.negotiate_contract(accepted_id));
  REQUIRE(system.contract(accepted_id)->reward.count == 4);
  REQUIRE_FALSE(system.contract(accepted_id)->negotiated);
  REQUIRE(close(system.reputation(6), 0.0f));

  // Отклонённый оффер торговать нельзя.
  const std::uint32_t declined = add_offer(system, 7, 4, 100000);
  REQUIRE(system.decline_contract(declined));
  REQUIRE_FALSE(system.negotiate_contract(declined));
  REQUIRE(system.contract(declined)->reward.count == 4);
  REQUIRE_FALSE(system.contract(declined)->negotiated);
  REQUIRE(close(system.reputation(7), 0.0f));

  // Нулевые кнобы: награда/репутация не меняются, флаг negotiated ставится.
  TradeSystem::Config zero_config;
  zero_config.negotiate_reward_bonus = 0.0f;
  zero_config.negotiate_reputation_cost = 0.0f;
  TradeSystem zero(zero_config);
  const std::uint32_t plain = add_offer(zero, 8, 4, 100000);
  REQUIRE(zero.negotiate_contract(plain));
  REQUIRE(zero.contract(plain)->negotiated);
  REQUIRE(zero.contract(plain)->reward.count == 4);
  REQUIRE(close(zero.reputation(8), 0.0f));
  REQUIRE_FALSE(zero.negotiate_contract(plain));

  // Отрицательная стоимость/NaN-бонус санитизируются в 0.
  TradeSystem::Config bad_config;
  bad_config.negotiate_reward_bonus = std::numeric_limits<float>::quiet_NaN();
  bad_config.negotiate_reputation_cost = -1.0f;
  TradeSystem bad(bad_config);
  const std::uint32_t bad_offer = add_offer(bad, 9, 4, 100000);
  REQUIRE(bad.negotiate_contract(bad_offer));
  REQUIRE(bad.contract(bad_offer)->reward.count == 4);
  REQUIRE(close(bad.reputation(9), 0.0f));
}

TEST_CASE("economy_trade: robbery_chance_for matches caravan chance on all profiles",
          "[economy_trade]") {
  TradeSystem::Config config;
  config.robbery_base = 0.4f;
  config.max_robbery = 0.95f;
  config.cargo_risk_weight = 0.5f;
  TradeSystem system(config);

  const CaravanKind kinds[] = {CaravanKind::Pack, CaravanKind::Freight, CaravanKind::Armored};
  for (const CaravanKind kind : kinds) {
    const trade::CaravanProfile profile = trade::caravan_profile(kind);
    REQUIRE(profile.capacity > 0);
    REQUIRE(profile.guard_required > 0);

    // Совпадение с robbery_chance(caravan) для разных guard/cargo.
    for (std::uint32_t guard = 0; guard <= static_cast<std::uint32_t>(profile.guard_required);
         ++guard) {
      const std::uint32_t units_options[] = {0u, profile.capacity / 2u, profile.capacity};
      for (const std::uint32_t units : units_options) {
        const std::uint32_t id = system.spawn_caravan(kind, 1, make_route(100), 0);
        REQUIRE(system.set_guard(id, guard));
        if (units > 0u) {
          REQUIRE(system.add_cargo(id, make_stack(5, static_cast<std::uint8_t>(units))));
        }
        const float expected = system.robbery_chance(*system.caravan(id));
        const float direct = system.robbery_chance_for(kind, guard, static_cast<float>(units));
        REQUIRE(close(direct, expected, 1e-6f));
      }
    }

    // guard >= guard_required -> 0.
    REQUIRE(system.robbery_chance_for(kind, profile.guard_required, 10.0f) == 0.0f);
    REQUIRE(system.robbery_chance_for(kind, profile.guard_required + 1u, 10.0f) == 0.0f);

    // cargo_units = 0 -> базовый шанс; capacity -> * (1 + cargo_risk_weight).
    const float base = system.robbery_chance_for(kind, 0, 0.0f);
    REQUIRE(base > 0.0f);
    const float full = system.robbery_chance_for(kind, 0, static_cast<float>(profile.capacity));
    REQUIRE(close(full, base * (1.0f + config.cargo_risk_weight), 1e-4f));

    // NaN/отрицательные санитизируются в 0 (базовый шанс), сверх capacity -> full.
    const float nan_value =
        system.robbery_chance_for(kind, 0, std::numeric_limits<float>::quiet_NaN());
    REQUIRE(close(nan_value, base, 1e-6f));
    REQUIRE(close(system.robbery_chance_for(kind, 0, -5.0f), base, 1e-6f));
    REQUIRE(close(system.robbery_chance_for(kind, 0, static_cast<float>(profile.capacity) * 2.0f),
                  full, 1e-6f));
  }
}

TEST_CASE("economy_trade: delay_caravan rejects non-EnRoute without changing late_days",
          "[economy_trade]") {
  constexpr std::uint32_t kDay = trade::kTradeTicksPerDay;
  TradeSystem system(TradeSystem::Config{0.0f, 0.95f});
  const std::uint32_t id = system.spawn_caravan(CaravanKind::Pack, 7, make_route(1), 0);
  REQUIRE(link_escort_contract(system, id, 7));
  REQUIRE(system.delay_caravan(id, 2));

  // ETA 1 день + 2 дня задержки = прибытие на 3-й день, late_days == stall_days.
  system.advance_day(3u * kDay);
  REQUIRE(system.caravan(id)->status == CaravanStatus::Arriving);
  REQUIRE(system.caravan(id)->stall_days == 2u);
  REQUIRE(system.caravan(id)->late_days == 2u);

  // После прибытия delay_caravan — false, stall_days и late_days не меняются.
  REQUIRE_FALSE(system.delay_caravan(id, 1));
  REQUIRE(system.caravan(id)->stall_days == 2u);
  REQUIRE(system.caravan(id)->late_days == 2u);

  // max_delay_days == 0 отключает задержку: false, опоздания нет.
  TradeSystem::Config no_delay;
  no_delay.robbery_base = 0.0f;
  no_delay.max_delay_days = 0;
  TradeSystem capped(no_delay);
  const std::uint32_t plain_id = capped.spawn_caravan(CaravanKind::Pack, 8, make_route(1), 0);
  REQUIRE(link_escort_contract(capped, plain_id, 8));
  REQUIRE_FALSE(capped.delay_caravan(plain_id, 1));
  REQUIRE(capped.caravan(plain_id)->stall_days == 0u);
  capped.advance_day(kDay);
  REQUIRE(capped.caravan(plain_id)->status == CaravanStatus::Arriving);
  REQUIRE(capped.caravan(plain_id)->late_days == 0u);
}
