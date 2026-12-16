// tests/economy/trade/test_trade.cpp — тесты задач M8-TRADE-01 и M8-TRADE-02.
//
// Зона: tests/economy/trade/** (AGENTS.md §2).
//
// Покрытие:
//   * караван создаётся, ETA убывает, прибывает, груз доставлен;
//   * жизненный цикл прибывшего каравана Arriving -> Trading -> Leaving -> Gone
//     детерминирован от времени;
//   * маршрут: число дней задаёт ETA, world_pos едет по дороге между
//     origin/destination;
//   * опоздание снижает стоимость доставленного груза (price_factor);
//   * прибытие оценивает груз через PriceSource-колбэк (связь с рынком без
//     include market.hpp) и продвигает привязанный контракт доставки;
//   * контракт выполняется только при достатке товара и списывает его ровно
//     один раз; при недостатке товара не списывается ничего; прямой
//     advance_progress для Delivery без списания отклоняется;
//   * ограбление проваливает привязанные Delivery и Escort;
//   * списание по uint8-стекам не переполняет count и идёт через несколько
//     стеков;
//   * контракт проваливается по дедлайну (штраф репутации, без повторного
//     штрафа и выдачи награды);
//   * охрана снижает шанс ограбления до нуля; без охраны караваны грабят,
//     груз теряется, событие Robbed фиксируется;
//   * 100 караванов × 100 дней укладываются в бюджет (5 мс/день Release,
//     10 мс/день Debug); 1000 караванов проверяет отдельный trade_perf;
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

bool has_event(const TradeSystem& system, TradeEventKind kind) {
  for (const trade::TradeEvent& event : system.events()) {
    if (event.kind == kind) {
      return true;
    }
  }
  return false;
}

const trade::TradeEvent* find_event(const TradeSystem& system, TradeEventKind kind) {
  for (const trade::TradeEvent& event : system.events()) {
    if (event.kind == kind) {
      return &event;
    }
  }
  return nullptr;
}

// Привязывает к каравану контракт фракции `faction` (Escort, без товара):
// такой караван считается караваном игрока для штрафа за опоздание.
bool link_escort_contract(TradeSystem& system, std::uint32_t caravan_id, nd::FactionId faction) {
  TradeContract contract;
  contract.kind = nd::ContractKind::Escort;
  contract.faction = faction;
  contract.required = 1;
  const std::uint32_t contract_id = system.add_contract(contract);
  return system.link_contract(caravan_id, contract_id);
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

TEST_CASE("economy_trade: arrival values cargo and completes linked delivery", "[economy_trade]") {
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

TEST_CASE("economy_trade: contract fails on deadline with reputation penalty", "[economy_trade]") {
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

TEST_CASE("economy_trade: guards deter robbery, unguarded caravans get robbed", "[economy_trade]") {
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
  const std::uint32_t armored =
      safeguarded.spawn_caravan(CaravanKind::Armored, 2, make_route(1000), 0);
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

  // M47-ECON-TRADE-01 acceptance: 100 караванов × 100 дней <= 0.2 мс/день в
  // Debug; для санитайзеров порог ослаблен (как в trade_perf.cpp).
#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  constexpr double kBudgetMsPerDay = 5.0; // sanitizers: бюджет ослаблен
#else
  constexpr double kBudgetMsPerDay = 0.2;
#endif
  REQUIRE(per_day_ms < kBudgetMsPerDay);
}

TEST_CASE("economy_trade: lifecycle Arriving -> Trading -> Leaving -> Gone", "[economy_trade]") {
  TradeSystem system(TradeSystem::Config{0.0f, 0.95f});

  const std::uint32_t id = system.spawn_caravan(CaravanKind::Pack, 3, make_route(1), 0);
  REQUIRE(system.caravan(id)->planned_days == 1u);
  REQUIRE(system.caravan(id)->eta_tick == trade::kTradeTicksPerDay);
  REQUIRE(system.caravan(id)->status == CaravanStatus::EnRoute);

  // День прибытия: Arriving (и legacy-alias Arrived — то же значение).
  system.advance_day(trade::kTradeTicksPerDay);
  REQUIRE(system.caravan(id)->status == CaravanStatus::Arriving);
  REQUIRE(system.caravan(id)->status == CaravanStatus::Arrived);
  REQUIRE(system.caravan(id)->arrival_tick == trade::kTradeTicksPerDay);
  REQUIRE(has_event(system, TradeEventKind::Arrived));

  // Каждый следующий день — следующая фаза, детерминированно.
  system.advance_day(2u * trade::kTradeTicksPerDay);
  REQUIRE(system.caravan(id)->status == CaravanStatus::Trading);
  REQUIRE(has_event(system, TradeEventKind::Trading));

  system.advance_day(3u * trade::kTradeTicksPerDay);
  REQUIRE(system.caravan(id)->status == CaravanStatus::Leaving);
  REQUIRE(has_event(system, TradeEventKind::Leaving));

  system.advance_day(4u * trade::kTradeTicksPerDay);
  REQUIRE(system.caravan(id)->status == CaravanStatus::Gone);
  REQUIRE(has_event(system, TradeEventKind::Gone));
  REQUIRE(system.arrived_count() == 1u);

  // Дальше состояние не меняется (Gone — конечная фаза).
  system.advance_day(100u * trade::kTradeTicksPerDay);
  REQUIRE(system.caravan(id)->status == CaravanStatus::Gone);
}

TEST_CASE("economy_trade: route days drive ETA and world position", "[economy_trade]") {
  TradeRoute route;
  route.origin_post = 1;
  route.destination_post = 2;
  route.distance = 5;
  route.days = 4; // явный срок важнее distance/travel_factor
  route.origin = nd::Vec3i{0, 0, 0};
  route.destination = nd::Vec3i{20, 0, 0};

  REQUIRE(trade::route_days(route, CaravanKind::Pack) == 4u);
  REQUIRE(trade::route_days(make_route(3), CaravanKind::Pack) == 3u);

  TradeSystem system(TradeSystem::Config{0.0f, 0.95f});
  const std::uint32_t id = system.spawn_caravan(CaravanKind::Pack, 1, route, 0);
  REQUIRE(system.caravan(id)->planned_days == 4u);
  REQUIRE(system.caravan(id)->eta_tick == 4u * trade::kTradeTicksPerDay);
  REQUIRE(system.caravan(id)->world_pos.x == 0);

  // Дорога линейна по времени: четверть -> 5 клеток, половина -> 10.
  system.advance_day(1u * trade::kTradeTicksPerDay);
  REQUIRE(system.caravan(id)->world_pos.x == 5);
  system.advance_day(2u * trade::kTradeTicksPerDay);
  REQUIRE(system.caravan(id)->world_pos.x == 10);

  // Прибытие ставит караван в конец дороги без опоздания.
  system.advance_day(4u * trade::kTradeTicksPerDay);
  REQUIRE(system.caravan(id)->status == CaravanStatus::Arriving);
  REQUIRE(system.caravan(id)->world_pos.x == 20);
  REQUIRE(system.caravan(id)->late_days == 0u);
}

TEST_CASE("economy_trade: lateness lowers delivered value", "[economy_trade]") {
  const TradeRoute route = make_route(1); // один день пути

  TradeSystem on_time(TradeSystem::Config{0.0f, 0.95f});
  const std::uint32_t on_time_id = on_time.spawn_caravan(CaravanKind::Pack, 2, route, 0);
  REQUIRE(on_time.add_cargo(on_time_id, make_stack(9, 4)));
  float unit_price = 5.0f;
  const PriceSource prices{&unit_price, fixed_unit_value};
  on_time.advance_day(trade::kTradeTicksPerDay, &prices);
  REQUIRE(on_time.caravan(on_time_id)->late_days == 0u);
  REQUIRE(close(on_time.caravan(on_time_id)->price_factor, 1.0f));
  REQUIRE(close(on_time.caravan(on_time_id)->delivered_value, 20.0f)); // 5 * 4

  // Пропустили день прибытия: опоздание ровно на день.
  TradeSystem late(TradeSystem::Config{0.0f, 0.95f});
  const std::uint32_t late_id = late.spawn_caravan(CaravanKind::Pack, 2, route, 0);
  REQUIRE(late.add_cargo(late_id, make_stack(9, 4)));
  late.advance_day(2u * trade::kTradeTicksPerDay, &prices);
  REQUIRE(late.caravan(late_id)->late_days == 1u);
  REQUIRE(close(late.caravan(late_id)->price_factor, 0.85f));    // 1 - 1*0.15
  REQUIRE(close(late.caravan(late_id)->delivered_value, 17.0f)); // 20 * 0.85
  const trade::TradeEvent* delayed = find_event(late, TradeEventKind::Delayed);
  REQUIRE(delayed != nullptr);
  REQUIRE(delayed->late_days == 1u);
}

TEST_CASE("economy_trade: delivery contract deducts goods exactly once", "[economy_trade]") {
  TradeSystem system(TradeSystem::Config{0.0f, 0.95f});

  TradeContract delivery;
  delivery.kind = nd::ContractKind::Delivery;
  delivery.faction = 7;
  delivery.required = 5;
  delivery.deadline = 100000;
  delivery.demand.def = 42;
  delivery.reward.def = 1;
  delivery.reward.count = 1;
  const std::uint32_t contract_id = system.add_contract(delivery);

  const std::uint32_t caravan_id = system.spawn_caravan(CaravanKind::Pack, 7, make_route(1), 0);
  REQUIRE(system.add_cargo(caravan_id, make_stack(42, 6))); // ровно нужный товар
  REQUIRE(system.add_cargo(caravan_id, make_stack(43, 2))); // другой товар не трогаем
  REQUIRE(system.link_contract(caravan_id, contract_id));

  system.advance_day(trade::kTradeTicksPerDay);
  REQUIRE(system.contract(contract_id)->completed);
  REQUIRE(system.contract(contract_id)->progress == 5u);
  REQUIRE(system.contract(contract_id)->goods_deducted);
  REQUIRE(system.caravan(caravan_id)->cargo_units() == 3u); // 6-5 + 2

  // Повторные дни не списывают товар ещё раз.
  system.advance_day(2u * trade::kTradeTicksPerDay);
  system.advance_day(3u * trade::kTradeTicksPerDay);
  REQUIRE(system.caravan(caravan_id)->cargo_units() == 3u);
  REQUIRE(system.contract(contract_id)->progress == 5u);

  nd::ItemStack reward;
  REQUIRE(system.claim(contract_id, &reward));
  REQUIRE(reward.def == 1);
  REQUIRE_FALSE(system.claim(contract_id, &reward)); // награда только один раз
}

TEST_CASE("economy_trade: delivery contract needs enough goods", "[economy_trade]") {
  TradeSystem system(TradeSystem::Config{0.0f, 0.95f});

  TradeContract delivery;
  delivery.kind = nd::ContractKind::Delivery;
  delivery.faction = 8;
  delivery.required = 5;
  delivery.deadline = 100000;
  delivery.demand.def = 42;
  const std::uint32_t contract_id = system.add_contract(delivery);

  const std::uint32_t caravan_id = system.spawn_caravan(CaravanKind::Pack, 8, make_route(1), 0);
  REQUIRE(system.add_cargo(caravan_id, make_stack(42, 2))); // не хватает
  REQUIRE(system.add_cargo(caravan_id, make_stack(43, 10)));
  REQUIRE(system.link_contract(caravan_id, contract_id));

  system.advance_day(trade::kTradeTicksPerDay);
  REQUIRE_FALSE(system.contract(contract_id)->completed);
  REQUIRE_FALSE(system.contract(contract_id)->goods_deducted);
  REQUIRE(system.contract(contract_id)->progress == 0u);
  REQUIRE_FALSE(system.contract(contract_id)->failed);
  REQUIRE(system.caravan(caravan_id)->cargo_units() == 12u); // ничего не списано
  REQUIRE_FALSE(has_event(system, TradeEventKind::ContractCompleted));
}

TEST_CASE("economy_trade: direct delivery progress requires deducted goods", "[economy_trade]") {
  TradeSystem system;

  TradeContract delivery;
  delivery.kind = nd::ContractKind::Delivery;
  delivery.faction = 10;
  delivery.required = 3;
  delivery.reward.def = 1;
  const std::uint32_t delivery_id = system.add_contract(delivery);

  // Прямой advance_progress без списания товара не закрывает Delivery.
  REQUIRE_FALSE(system.advance_progress(delivery_id, 3));
  REQUIRE_FALSE(system.contract(delivery_id)->completed);
  REQUIRE(system.contract(delivery_id)->progress == 0u);
  REQUIRE_FALSE(system.contract(delivery_id)->goods_deducted);

  nd::ItemStack reward;
  REQUIRE_FALSE(system.claim(delivery_id, &reward));

  // Остальные виды контрактов по-прежнему двигаются напрямую.
  TradeContract purchase;
  purchase.kind = nd::ContractKind::Purchase;
  purchase.faction = 10;
  purchase.required = 2;
  const std::uint32_t purchase_id = system.add_contract(purchase);
  REQUIRE(system.advance_progress(purchase_id, 2));
  REQUIRE(system.contract(purchase_id)->completed);
}

TEST_CASE("economy_trade: robbery fails linked escort contract", "[economy_trade]") {
  TradeSystem system(TradeSystem::Config{1.0f, 1.0f}); // гарантированное ограбление
  system.set_seed(1);

  TradeContract escort;
  escort.kind = nd::ContractKind::Escort;
  escort.faction = 5;
  escort.required = 2;
  escort.penalty_reputation = 0.3f;
  const std::uint32_t contract_id = system.add_contract(escort);

  const std::uint32_t caravan_id = system.spawn_caravan(CaravanKind::Pack, 5, make_route(1000), 0);
  REQUIRE(system.link_contract(caravan_id, contract_id));

  system.advance_day(trade::kTradeTicksPerDay);
  REQUIRE(system.caravan(caravan_id)->status == CaravanStatus::Robbed);
  REQUIRE(system.contract(contract_id)->failed);
  REQUIRE(close(system.reputation(5), -0.3f));
  REQUIRE_FALSE(has_event(system, TradeEventKind::ContractCompleted));
}

TEST_CASE("economy_trade: deduction is capped per uint8 stack", "[economy_trade]") {
  TradeSystem system(TradeSystem::Config{0.0f, 0.95f});

  TradeContract delivery;
  delivery.kind = nd::ContractKind::Delivery;
  delivery.faction = 11;
  delivery.required = 150; // больше одного uint8-стека
  delivery.demand.def = 42;
  const std::uint32_t contract_id = system.add_contract(delivery);

  // Freight: capacity 200, поэтому два стека по 100 проходят в трюм.
  const std::uint32_t caravan_id = system.spawn_caravan(CaravanKind::Freight, 11, make_route(1), 0);
  REQUIRE(system.add_cargo(caravan_id, make_stack(42, 100)));
  REQUIRE(system.add_cargo(caravan_id, make_stack(42, 100)));
  REQUIRE(system.link_contract(caravan_id, contract_id));

  system.advance_day(2u * trade::kTradeTicksPerDay);
  REQUIRE(system.contract(contract_id)->completed);
  REQUIRE(system.contract(contract_id)->progress == 150u);
  REQUIRE(system.contract(contract_id)->goods_deducted);
  REQUIRE(system.caravan(caravan_id)->cargo_units() == 50u); // 200 - 150
}

TEST_CASE("economy_trade: lifecycle and robbery are deterministic from seed/time",
          "[economy_trade]") {
  const auto run = [](std::uint64_t seed) {
    TradeSystem system(TradeSystem::Config{0.4f, 0.95f});
    system.set_seed(seed);
    for (std::uint32_t i = 0; i < 20; ++i) {
      TradeRoute route = make_route(2 + i % 3);
      const std::uint32_t id = system.spawn_caravan(static_cast<CaravanKind>(i % 3),
                                                    static_cast<nd::FactionId>(i % 4), route, 0);
      system.add_cargo(id, make_stack(5, 3));
    }
    for (int day = 1; day <= 12; ++day) {
      system.advance_day(static_cast<nd::Tick>(day) * trade::kTradeTicksPerDay);
    }
    return system;
  };

  const TradeSystem first = run(4242);
  const TradeSystem second = run(4242);
  REQUIRE(first.caravan_count() == second.caravan_count());
  REQUIRE(first.robbed_count() == second.robbed_count());
  REQUIRE(first.arrived_count() == second.arrived_count());
  for (std::uint32_t id = 1; id <= static_cast<std::uint32_t>(first.caravan_count()); ++id) {
    const trade::TradeCaravan* a = first.caravan(id);
    const trade::TradeCaravan* b = second.caravan(id);
    REQUIRE(a->status == b->status);
    REQUIRE(a->late_days == b->late_days);
    REQUIRE(a->cargo_units() == b->cargo_units());
  }
}

TEST_CASE("economy_trade: loaded cargo raises robbery risk without breaking guards",
          "[economy_trade]") {
  // M46-ECON-01: пустой трюм сохраняет базовый риск, полный — до (1 + weight).
  TradeSystem system(TradeSystem::Config{0.5f, 0.95f});

  const std::uint32_t empty_id = system.spawn_caravan(CaravanKind::Pack, 1, make_route(100), 0);
  const float empty_chance = system.robbery_chance(*system.caravan(empty_id));
  REQUIRE(empty_chance > 0.0f);

  const std::uint32_t loaded_id = system.spawn_caravan(CaravanKind::Pack, 1, make_route(100), 0);
  REQUIRE(system.add_cargo(loaded_id, make_stack(5, 40))); // Pack capacity 40: полный
  const float loaded_chance = system.robbery_chance(*system.caravan(loaded_id));
  REQUIRE(loaded_chance > empty_chance);
  REQUIRE(loaded_chance <= 0.95f); // потолок max_robbery

  // Частичный груз лежит между пустым и полным.
  const std::uint32_t half_id = system.spawn_caravan(CaravanKind::Pack, 1, make_route(100), 0);
  REQUIRE(system.add_cargo(half_id, make_stack(5, 20)));
  const float half_chance = system.robbery_chance(*system.caravan(half_id));
  REQUIRE(half_chance > empty_chance);
  REQUIRE(half_chance < loaded_chance);

  // Полный комплект охраны обнуляет риск независимо от груза.
  REQUIRE(system.set_guard(loaded_id, 2));
  REQUIRE(system.robbery_chance(*system.caravan(loaded_id)) == 0.0f);

  // Вес можно выключить: тогда груз на риск не влияет (обратная совместимость).
  TradeSystem::Config flat_config;
  flat_config.robbery_base = 0.5f;
  flat_config.cargo_risk_weight = 0.0f;
  TradeSystem flat(flat_config);
  const std::uint32_t a = flat.spawn_caravan(CaravanKind::Pack, 1, make_route(100), 0);
  const std::uint32_t b = flat.spawn_caravan(CaravanKind::Pack, 1, make_route(100), 0);
  REQUIRE(flat.add_cargo(b, make_stack(5, 40)));
  REQUIRE(flat.robbery_chance(*flat.caravan(a)) == flat.robbery_chance(*flat.caravan(b)));

  // Отрицательный вес не ломает риск: он зажимается снизу в 0.
  TradeSystem::Config negative_config;
  negative_config.robbery_base = 0.5f;
  negative_config.cargo_risk_weight = -3.0f;
  TradeSystem clamped(negative_config);
  const std::uint32_t c = clamped.spawn_caravan(CaravanKind::Pack, 1, make_route(100), 0);
  const std::uint32_t d = clamped.spawn_caravan(CaravanKind::Pack, 1, make_route(100), 0);
  REQUIRE(clamped.add_cargo(d, make_stack(5, 40)));
  REQUIRE(clamped.robbery_chance(*clamped.caravan(c)) ==
          clamped.robbery_chance(*clamped.caravan(d)));
}

TEST_CASE("economy_trade: cargo_risk_weight_cap_above_one", "[economy_trade]") {
  // M47-ECON-LATE: вес выше kMaxCargoRiskWeight (1.0) зажимается сверху —
  // полный трюм даёт ровно множитель 2.0, а не уходит в общий потолок max_robbery.
  TradeSystem::Config config;
  config.robbery_base = 0.2f;
  config.max_robbery = 0.95f;
  config.cargo_risk_weight = 5.0f;
  TradeSystem clamped(config);
  const std::uint32_t empty_id = clamped.spawn_caravan(CaravanKind::Pack, 1, make_route(100), 0);
  const std::uint32_t full_id = clamped.spawn_caravan(CaravanKind::Pack, 1, make_route(100), 0);
  REQUIRE(clamped.add_cargo(full_id, make_stack(5, 40))); // Pack capacity 40: полный
  const float empty_chance = clamped.robbery_chance(*clamped.caravan(empty_id));
  const float full_chance = clamped.robbery_chance(*clamped.caravan(full_id));
  REQUIRE(empty_chance > 0.0f);
  REQUIRE(full_chance < config.max_robbery); // не упираемся в общий потолок
  REQUIRE(close(full_chance, empty_chance * (1.0f + trade::kMaxCargoRiskWeight), 1e-4f));

  // Ровно kMaxCargoRiskWeight = 1.0 даёт тот же потолок 2×.
  TradeSystem::Config unit_config = config;
  unit_config.cargo_risk_weight = trade::kMaxCargoRiskWeight;
  TradeSystem unit(unit_config);
  const std::uint32_t unit_full_id = unit.spawn_caravan(CaravanKind::Pack, 1, make_route(100), 0);
  REQUIRE(unit.add_cargo(unit_full_id, make_stack(5, 40)));
  REQUIRE(close(unit.robbery_chance(*unit.caravan(unit_full_id)), full_chance, 1e-6f));
}

TEST_CASE("economy_trade: late arrival costs faction reputation exactly once", "[economy_trade]") {
  constexpr std::uint32_t kDay = trade::kTradeTicksPerDay;

  // Вовремя: репутация не меняется.
  TradeSystem on_time(TradeSystem::Config{0.0f, 0.95f});
  const std::uint32_t on_time_id = on_time.spawn_caravan(CaravanKind::Pack, 3, make_route(1), 0);
  REQUIRE(link_escort_contract(on_time, on_time_id, 3));
  on_time.advance_day(kDay);
  REQUIRE(on_time.caravan(on_time_id)->late_days == 0u);
  REQUIRE(close(on_time.reputation(3), 0.0f));

  // Опоздание на 3 дня: штраф 3 * 0.05 = 0.15, репутация падает (караван
  // игрока: контракт той же фракции привязан).
  TradeSystem late(TradeSystem::Config{0.0f, 0.95f});
  const std::uint32_t late_id = late.spawn_caravan(CaravanKind::Pack, 3, make_route(1), 0);
  REQUIRE(link_escort_contract(late, late_id, 3));
  late.advance_day(4u * kDay); // ETA был 1 день
  REQUIRE(late.caravan(late_id)->late_days == 3u);
  REQUIRE(close(late.reputation(3), -0.15f));

  // Повторные дни штраф не копят: прибытие наблюдается один раз.
  late.advance_day(5u * kDay);
  late.advance_day(6u * kDay);
  REQUIRE(close(late.reputation(3), -0.15f));

  // Очень поздняя доставка упирается в потолок max_late_reputation_penalty.
  TradeSystem very_late(TradeSystem::Config{0.0f, 0.95f});
  const std::uint32_t very_late_id =
      very_late.spawn_caravan(CaravanKind::Pack, 4, make_route(1), 0);
  REQUIRE(link_escort_contract(very_late, very_late_id, 4));
  very_late.advance_day(20u * kDay); // 19 дней опоздания
  REQUIRE(very_late.caravan(very_late_id)->late_days == 19u);
  REQUIRE(close(very_late.reputation(4), -0.30f)); // cap, а не 0.95

  // Штраф можно отключить нулём: репутация остаётся нетронутой.
  TradeSystem::Config no_penalty_config;
  no_penalty_config.late_reputation_penalty = 0.0f;
  TradeSystem no_penalty(no_penalty_config);
  const std::uint32_t free_id = no_penalty.spawn_caravan(CaravanKind::Pack, 5, make_route(1), 0);
  REQUIRE(link_escort_contract(no_penalty, free_id, 5));
  no_penalty.advance_day(4u * kDay);
  REQUIRE(no_penalty.caravan(free_id)->late_days == 3u);
  REQUIRE(close(no_penalty.reputation(5), 0.0f));
}

TEST_CASE("economy_trade: npc_late_caravan_keeps_reputation", "[economy_trade]") {
  constexpr std::uint32_t kDay = trade::kTradeTicksPerDay;

  // Пустой NPC-караван без контракта опаздывает на 3 дня, но репутация
  // фракции не меняется: штраф за опоздание — только для караванов игрока.
  TradeSystem npc(TradeSystem::Config{0.0f, 0.95f});
  const std::uint32_t npc_id = npc.spawn_caravan(CaravanKind::Pack, 6, make_route(1), 0);
  npc.advance_day(4u * kDay);
  REQUIRE(npc.caravan(npc_id)->late_days == 3u);
  REQUIRE(npc.caravan(npc_id)->linked_contract == 0u);
  REQUIRE(close(npc.reputation(6), 0.0f));

  // Контракт чужой фракции не делает караван игрока владельцем: репутация
  // не меняется ни у фракции каравана, ни у фракции контракта.
  TradeSystem foreign(TradeSystem::Config{0.0f, 0.95f});
  const std::uint32_t foreign_id = foreign.spawn_caravan(CaravanKind::Pack, 7, make_route(1), 0);
  REQUIRE(link_escort_contract(foreign, foreign_id, 8));
  foreign.advance_day(4u * kDay);
  REQUIRE(foreign.caravan(foreign_id)->late_days == 3u);
  REQUIRE(close(foreign.reputation(7), 0.0f));
  REQUIRE(close(foreign.reputation(8), 0.0f));
}

TEST_CASE("economy_trade: main daily tempo never marks caravans late", "[economy_trade]") {
  // Темп main.cpp:3173-3188 и 3866-3879: караваны спавнятся на старте с
  // route.days 1 и 2, advance_day вызывается ровно раз в сутки на границе дня
  // (1200 тиков). ETA кратен суткам, поэтому без delay_caravan (буря/снег)
  // late_days == 0; достижимость штрафа проверяет соседний delay_caravan-тест.
  constexpr std::uint32_t kDay = trade::kTradeTicksPerDay;
  TradeSystem system(TradeSystem::Config{0.0f, 0.95f});
  const std::uint32_t pack_id = system.spawn_caravan(CaravanKind::Pack, 1, make_route(1), 0);
  TradeRoute freight = make_route(1);
  freight.days = 2;
  const std::uint32_t freight_id = system.spawn_caravan(CaravanKind::Freight, 2, freight, 0);
  REQUIRE(link_escort_contract(system, pack_id, 1));
  REQUIRE(link_escort_contract(system, freight_id, 2));
  for (std::uint32_t day = 1; day <= 6; ++day) {
    system.advance_day(day * kDay);
    REQUIRE(system.caravan(pack_id)->late_days == 0u);
    REQUIRE(system.caravan(freight_id)->late_days == 0u);
  }
  REQUIRE(close(system.reputation(1), 0.0f));
  REQUIRE(close(system.reputation(2), 0.0f));
}

TEST_CASE("economy_trade: delay_caravan makes late penalty reachable in daily tempo",
          "[economy_trade]") {
  // M47-ECON-LATE/D-014: буря в день прибытия вызывает delay_caravan(id, 1)
  // до advance_day; караван приходит на сутки позже ETA, late_days == 1 и
  // штраф репутации срабатывает на обычном суточном шаге.
  constexpr std::uint32_t kDay = trade::kTradeTicksPerDay;
  TradeSystem system(TradeSystem::Config{0.0f, 0.95f});
  const std::uint32_t id = system.spawn_caravan(CaravanKind::Pack, 3, make_route(1), 0);
  REQUIRE(link_escort_contract(system, id, 3));
  REQUIRE(system.delay_caravan(id, 1));
  REQUIRE(system.caravan(id)->stall_days == 1u);
  REQUIRE(system.eta_ticks_remaining(id, kDay) == kDay);

  system.advance_day(kDay); // ETA был 1 день, но задержка +1 день
  REQUIRE(system.caravan(id)->status == CaravanStatus::EnRoute);
  REQUIRE(system.caravan(id)->late_days == 0u);
  REQUIRE(close(system.reputation(3), 0.0f));

  system.advance_day(2u * kDay);
  REQUIRE(system.caravan(id)->status == CaravanStatus::Arriving);
  REQUIRE(system.caravan(id)->late_days == 1u);
  REQUIRE(close(system.reputation(3), -0.05f));
  REQUIRE(close(system.caravan(id)->price_factor, 0.85f));

  // NPC-караван (без контракта) не задерживается.
  TradeSystem npc(TradeSystem::Config{0.0f, 0.95f});
  const std::uint32_t npc_id = npc.spawn_caravan(CaravanKind::Pack, 4, make_route(1), 0);
  REQUIRE_FALSE(npc.delay_caravan(npc_id, 1));
  REQUIRE(npc.caravan(npc_id)->stall_days == 0u);
  npc.advance_day(kDay);
  REQUIRE(npc.caravan(npc_id)->late_days == 0u);
  REQUIRE(close(npc.reputation(4), 0.0f));

  // Кап max_delay_days = 3: четвёртый день отклоняется без изменения состояния.
  TradeSystem capped(TradeSystem::Config{0.0f, 0.95f});
  const std::uint32_t slow_id = capped.spawn_caravan(CaravanKind::Pack, 5, make_route(1), 0);
  REQUIRE(link_escort_contract(capped, slow_id, 5));
  REQUIRE(capped.delay_caravan(slow_id, 1));
  REQUIRE(capped.delay_caravan(slow_id, 1));
  REQUIRE(capped.delay_caravan(slow_id, 1));
  REQUIRE(capped.caravan(slow_id)->stall_days == 3u);
  REQUIRE_FALSE(capped.delay_caravan(slow_id, 1));
  REQUIRE(capped.caravan(slow_id)->stall_days == 3u);
  REQUIRE_FALSE(capped.delay_caravan(slow_id, 0));
  capped.advance_day(4u * kDay); // ETA 1 день + 3 дня задержки
  REQUIRE(capped.caravan(slow_id)->status == CaravanStatus::Arriving);
  REQUIRE(capped.caravan(slow_id)->late_days == 3u);
  REQUIRE(close(capped.reputation(5), -0.15f));

  // После прибытия задерживать нечего.
  REQUIRE_FALSE(capped.delay_caravan(slow_id, 1));
}

TEST_CASE("economy_trade: late arrival after failed deadline is not fined twice",
          "[economy_trade]") {
  // M47-ECON-LATE: если дедлайн контракта уже провалил его (fail_contract
  // списал penalty_reputation = 0.20), опоздание не списывает ещё 0.05/день.
  constexpr std::uint32_t kDay = trade::kTradeTicksPerDay;
  TradeSystem system(TradeSystem::Config{0.0f, 0.95f});
  const std::uint32_t caravan_id = system.spawn_caravan(CaravanKind::Pack, 3, make_route(1), 0);
  TradeContract contract;
  contract.kind = nd::ContractKind::Escort;
  contract.faction = 3;
  contract.required = 1;
  contract.deadline = kDay; // срок истекает в день планового прибытия
  contract.penalty_reputation = 0.20f;
  const std::uint32_t contract_id = system.add_contract(contract);
  REQUIRE(system.link_contract(caravan_id, contract_id));
  REQUIRE(system.delay_caravan(caravan_id, 1));

  system.advance_day(kDay); // караван ещё в пути, срок прошёл -> провал
  REQUIRE(system.contract(contract_id)->failed);
  REQUIRE(close(system.reputation(3), -0.20f));

  system.advance_day(2u * kDay); // прибытие с late_days == 1, контракт уже failed
  REQUIRE(system.caravan(caravan_id)->status == CaravanStatus::Arriving);
  REQUIRE(system.caravan(caravan_id)->late_days == 1u);
  REQUIRE(close(system.reputation(3), -0.20f)); // не -0.25
}

TEST_CASE("economy_trade: repeated construction releases state (RAII)", "[economy_trade]") {
  for (int i = 0; i < 1000; ++i) {
    TradeSystem system(TradeSystem::Config{0.1f, 0.9f});
    system.set_seed(static_cast<std::uint64_t>(i));

    const nd::Tick now = static_cast<nd::Tick>(i) * trade::kTradeTicksPerDay;
    const std::uint32_t caravan_id = system.spawn_caravan(
        CaravanKind::Freight, static_cast<nd::FactionId>(i % 5), make_route(1), now);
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
