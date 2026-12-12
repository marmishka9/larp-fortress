// tests/economy/trade/test_trade.cpp — тесты задачи M8-TRADE-01.
//
// Зона: tests/economy/trade/** (AGENTS.md §2).
//
// Покрытие:
//   * караван создаётся, ETA убывает, прибывает, груз доставлен;
//   * прибытие оценивает груз через PriceSource-колбэк (связь с рынком без
//     include market.hpp) и продвигает привязанный контракт доставки;
//   * контракт выполняется (награда + репутация) и проваливается по дедлайну
//     (штраф репутации, без повторного штрафа и выдачи награды);
//   * охрана снижает шанс ограбления до нуля; без охраны караваны грабят,
//     груз теряется, событие Robbed фиксируется;
//   * 100 караванов × 100 дней укладываются в бюджет (5 мс/день Release,
//     10 мс/день Debug);
//   * повторное создание/удаление систем (RAII; утечки ловит ASan-сборка).
//
// Бюджеты — docs/PERFORMANCE.md §2; здесь мягкий запас на Debug, как в
// tests/economy/market/test_market.cpp.

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "trade.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace trade = nd::trade;

using trade::CaravanKind;
using trade::CaravanStatus;
using trade::PriceSource;
using trade::TradeContract;
using trade::TradeEventKind;
using trade::TradeRoute;
using trade::TradeSystem;

namespace {

using Clock = std::chrono::steady_clock;

bool close(float a, float b, float tolerance = 1e-3f) {
  const float diff = a - b;
  return diff <= tolerance && diff >= -tolerance;
}

double millis(Clock::duration duration) {
  return std::chrono::duration<double, std::milli>(duration).count();
}

nd::ItemStack make_stack(nd::DefId def, std::uint8_t count) {
  nd::ItemStack stack;
  stack.def = def;
  stack.count = count;
  return stack;
}

// Колбэк оценки: цена за единицу — из переданного float.
float fixed_unit_value(void* ctx, nd::DefId) {
  return *static_cast<const float*>(ctx);
}

TradeRoute make_route(std::uint32_t distance) {
  TradeRoute route;
  route.origin_post = 1;
  route.destination_post = 2;
  route.distance = distance;
  return route;
}

} // namespace

TEST_CASE("economy_trade: caravan spawns, ETA falls, arrives with cargo", "[economy_trade]") {
  TradeSystem system(TradeSystem::Config{0.0f, 0.95f}); // без ограблений

  const std::uint32_t id = system.spawn_caravan(CaravanKind::Pack, 1, make_route(2), 0);
  REQUIRE(id == 1u);
  REQUIRE(system.caravan_count() == 1u);

  const trade::TradeCaravan* caravan = system.caravan(id);
  REQUIRE(caravan != nullptr);
  REQUIRE(caravan->status == CaravanStatus::EnRoute);
  REQUIRE(caravan->eta_tick == 2400u); // 2 дня * 1200 тиков

  // ETA убывает по мере хода времени.
  REQUIRE(system.eta_ticks_remaining(id, 0) == 2400u);
  REQUIRE(system.eta_ticks_remaining(id, 1200) == 1200u);
  REQUIRE(system.eta_ticks_remaining(id, 2400) == 0u);

  REQUIRE(system.add_cargo(id, make_stack(10, 5)));
  REQUIRE(system.caravan(id)->cargo_units() == 5u);

  // Полдня — ещё в пути, ничего не доставлено.
  system.advance_day(1200);
  REQUIRE(system.caravan(id)->status == CaravanStatus::EnRoute);
  REQUIRE_FALSE(system.caravan(id)->cargo_delivered);

  // Дошли до ETA.
  system.advance_day(2400);
  caravan = system.caravan(id);
  REQUIRE(caravan->status == CaravanStatus::Arrived);
  REQUIRE(caravan->cargo_delivered);
  REQUIRE(caravan->cargo.size() == 1u);
  REQUIRE(system.arrived_count() == 1u);

  // Груз сверх трюма (Pack capacity 40) не принимается.
  const std::uint32_t full = system.spawn_caravan(CaravanKind::Pack, 1, make_route(1), 0);
  REQUIRE_FALSE(system.add_cargo(full, make_stack(1, 255)));
  REQUIRE(system.add_cargo(full, make_stack(1, 40)));
  REQUIRE_FALSE(system.add_cargo(full, make_stack(1, 1))); // уже полон
}

TEST_CASE("economy_trade: arrival values cargo and completes linked delivery",
          "[economy_trade]") {
  TradeSystem system(TradeSystem::Config{0.0f, 0.95f});

  TradeContract delivery;
  delivery.kind = nd::ContractKind::Delivery;
  delivery.faction = 4;
  delivery.required = 3;
  delivery.deadline = 100000;
  delivery.reward.def = 1;
  delivery.reward.count = 2;
  delivery.reward_reputation = 0.25f;
  const std::uint32_t contract_id = system.add_contract(delivery);
  REQUIRE(contract_id == 1u);

  const std::uint32_t caravan_id = system.spawn_caravan(CaravanKind::Pack, 4, make_route(1), 0);
  REQUIRE(system.add_cargo(caravan_id, make_stack(7, 3)));
  REQUIRE(system.link_contract(caravan_id, contract_id));

  float unit_price = 2.5f;
  const PriceSource prices{&unit_price, fixed_unit_value};

  system.advance_day(1200, &prices);

  const trade::TradeCaravan* caravan = system.caravan(caravan_id);
  REQUIRE(caravan->status == CaravanStatus::Arrived);
  REQUIRE(caravan->cargo_delivered);
  REQUIRE(close(caravan->delivered_value, 7.5f)); // 2.5 * 3
  REQUIRE(system.contract(contract_id)->completed);
  REQUIRE(system.contract(contract_id)->progress == 3u);

  nd::ItemStack reward;
  REQUIRE(system.claim(contract_id, &reward));
  REQUIRE(reward.def == 1);
  REQUIRE(reward.count == 2);
  REQUIRE(system.contract(contract_id)->claimed);
  REQUIRE(close(system.reputation(4), 0.25f));
}

TEST_CASE("economy_trade: contract fails on deadline with reputation penalty",
          "[economy_trade]") {
  TradeSystem system;

  TradeContract purchase;
  purchase.kind = nd::ContractKind::Purchase;
  purchase.faction = 6;
  purchase.required = 10;
  purchase.deadline = 100;
  purchase.penalty_reputation = 0.4f;
  const std::uint32_t id = system.add_contract(purchase);

  system.advance_day(99);
  REQUIRE_FALSE(system.contract(id)->failed);

  system.advance_day(100); // now >= deadline, прогресса нет
  REQUIRE(system.contract(id)->failed);
  REQUIRE(close(system.reputation(6), -0.4f));

  // Провал не повторяется: штраф не копится.
  system.advance_day(5000);
  REQUIRE(close(system.reputation(6), -0.4f));

  // Награда по проваленному контракту не выдаётся.
  nd::ItemStack reward;
  REQUIRE_FALSE(system.claim(id, &reward));
}

TEST_CASE("economy_trade: guards deter robbery, unguarded caravans get robbed",
          "[economy_trade]") {
  // Без охраны: 10 вьючных караванов и высокий базовый шанс — грабят.
  TradeSystem raided(TradeSystem::Config{0.9f, 0.95f});
  raided.set_seed(1234);

  for (int i = 0; i < 10; ++i) {
    const std::uint32_t id = raided.spawn_caravan(CaravanKind::Pack, 1, make_route(1000), 0);
    REQUIRE(raided.add_cargo(id, make_stack(5, 4)));
  }
  for (int day = 1; day <= 10; ++day) {
    raided.advance_day(static_cast<nd::Tick>(day) * trade::kTradeTicksPerDay);
  }
  REQUIRE(raided.robbed_count() > 0u);

  // Ограбленный караван теряет груз, событие Robbed зафиксировано.
  const trade::TradeCaravan* robbed = nullptr;
  for (std::uint32_t id = 1; id <= static_cast<std::uint32_t>(raided.caravan_count()); ++id) {
    if (raided.caravan(id)->status == CaravanStatus::Robbed) {
      robbed = raided.caravan(id);
      break;
    }
  }
  REQUIRE(robbed != nullptr);
  REQUIRE(robbed->cargo.empty());

  bool saw_robbed_event = false;
  for (const trade::TradeEvent& event : raided.events()) {
    if (event.kind == TradeEventKind::Robbed) {
      saw_robbed_event = true;
    }
  }
  REQUIRE(saw_robbed_event);

  // Бронированные с полным комплектом охраны не грабятся.
  TradeSystem safeguarded(TradeSystem::Config{0.9f, 0.95f});
  safeguarded.set_seed(99);
  const std::uint32_t armored = safeguarded.spawn_caravan(CaravanKind::Armored, 2, make_route(1000), 0);
  REQUIRE(safeguarded.robbery_chance(*safeguarded.caravan(armored)) == 0.0f);
  for (int day = 1; day <= 20; ++day) {
    safeguarded.advance_day(static_cast<nd::Tick>(day) * trade::kTradeTicksPerDay);
  }
  REQUIRE(safeguarded.caravan(armored)->status == CaravanStatus::EnRoute);
  REQUIRE(safeguarded.robbed_count() == 0u);

  // Шанс ограбления падает с ростом охраны и обнуляется на guard_required.
  TradeSystem probe(TradeSystem::Config{0.8f, 0.95f});
  const std::uint32_t light = probe.spawn_caravan(CaravanKind::Pack, 1, make_route(1000), 0);
  const float unguarded = probe.robbery_chance(*probe.caravan(light));
  REQUIRE(probe.set_guard(light, 1));
  const float half_guarded = probe.robbery_chance(*probe.caravan(light));
  REQUIRE(probe.set_guard(light, 2)); // guard_required == 2
  const float fully_guarded = probe.robbery_chance(*probe.caravan(light));
  REQUIRE(unguarded > half_guarded);
  REQUIRE(half_guarded > 0.0f);
  REQUIRE(fully_guarded == 0.0f);
}

TEST_CASE("economy_trade: 100 caravans x 100 days fit the daily budget", "[economy_trade]") {
  constexpr std::size_t kCaravans = 100;
  constexpr int kDays = 100;

  TradeSystem system(TradeSystem::Config{0.0f, 0.95f});
  const TradeRoute route = make_route(100000); // ~120-240 млн тиков: за 100 дней не дойдут

  for (std::size_t i = 0; i < kCaravans; ++i) {
    const auto kind = static_cast<CaravanKind>(i % 3);
    system.spawn_caravan(kind, static_cast<nd::FactionId>(i % 7), route, 0);
  }
  for (int i = 0; i < 100; ++i) {
    TradeContract contract;
    contract.required = 1000000;
    contract.deadline = 1000000000;
    system.add_contract(contract);
  }
  REQUIRE(system.caravan_count() == kCaravans);
  REQUIRE(system.contract_count() == 100u);

  nd::Tick now = 0;
  for (int day = 0; day < 10; ++day) { // прогрев вне выборки
    now += trade::kTradeTicksPerDay;
    system.advance_day(now);
  }

  const Clock::time_point start = Clock::now();
  for (int day = 0; day < kDays; ++day) {
    now += trade::kTradeTicksPerDay;
    system.advance_day(now);
  }
  const double total_ms = millis(Clock::now() - start);
  const double per_day_ms = total_ms / static_cast<double>(kDays);
  std::printf("economy_trade: %zu caravans, %.4f ms/day (total %.3f ms / %d days)\n", kCaravans,
              per_day_ms, total_ms, kDays);

#if defined(NDEBUG)
  constexpr double kBudgetMsPerDay = 5.0;
#else
  constexpr double kBudgetMsPerDay = 10.0; // Debug: без оптимизаций
#endif
  REQUIRE(per_day_ms < kBudgetMsPerDay);
}

TEST_CASE("economy_trade: repeated construction releases state (RAII)", "[economy_trade]") {
  for (int i = 0; i < 1000; ++i) {
    TradeSystem system(TradeSystem::Config{0.1f, 0.9f});
    system.set_seed(static_cast<std::uint64_t>(i));

    const nd::Tick now = static_cast<nd::Tick>(i) * trade::kTradeTicksPerDay;
    const std::uint32_t caravan_id =
        system.spawn_caravan(CaravanKind::Freight, static_cast<nd::FactionId>(i % 5), make_route(1),
                             now);
    REQUIRE(system.add_cargo(caravan_id, make_stack(3, 2)));

    TradeContract contract;
    contract.required = 2;
    contract.deadline = now + 2000;
    const std::uint32_t contract_id = system.add_contract(contract);
    REQUIRE(system.link_contract(caravan_id, contract_id));

    system.advance_day(now + trade::kTradeTicksPerDay);
    system.claim(contract_id);
  }
  REQUIRE(true);
}
