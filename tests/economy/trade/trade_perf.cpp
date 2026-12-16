// tests/economy/trade/trade_perf.cpp — перф-тест задачи M8-TRADE-02.
//
// Зона: tests/economy/trade/** (AGENTS.md §2). Цель `trade_perf`, CTest
// `trade_perf`. Отдельный main без Catch2, чтобы бюджет проверялся и при
// fallback-раннере.
//
// Сцена: 1000 караванов с разными сроками (100..299 дней). Каждый день
// advance_day двигает дорогу, проверяет ограбление (шанс 0), прибытия, фазы
// Arriving -> Trading -> Leaving -> Gone и дедлайны контрактов. Часть
// караванов прибывает в пределах прогона, поэтому измерение включает и
// «горячий» путь в пути, и обработку событий прибытия.
//
// Бюджет (task M8-TRADE-02): p95 дневного тика <= 0.2 мс в Debug.
// В Release тот же порог выполняется с большим запасом; тест не отключается.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "trade.hpp"

namespace trade = nd::trade;

namespace {

using Clock = std::chrono::steady_clock;

double millis(Clock::duration duration) {
  return std::chrono::duration<double, std::milli>(duration).count();
}

nd::ItemStack make_stack(nd::DefId def, std::uint8_t count) {
  nd::ItemStack stack;
  stack.def = def;
  stack.count = count;
  return stack;
}

// M8-TRADE-03: 1000 караванов планируются по кратчайшим путям графа 32 постов,
// затем 200 дней тикают. Бюджет — 2 мс/день в Debug.
bool graph_schedule_scenario() {
  constexpr std::size_t kPosts = 32;
  constexpr std::size_t kCaravans = 1000;
  constexpr int kWarmupDays = 10;
  constexpr int kDays = 200;
#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  constexpr double kBudgetMsPerDay = 20.0; // sanitizers: бюджет ослаблен
#else
  constexpr double kBudgetMsPerDay = 2.0;
#endif

  trade::TradeGraph graph;
  for (std::size_t i = 0; i < kPosts; ++i) {
    graph.add_post(nd::Vec3i{static_cast<std::int16_t>(i), 0, 0},
                   static_cast<nd::FactionId>(i % 9u));
  }
  // Кольцо с разными длинами дорог: у каждого поста есть путь до любого другого.
  for (std::size_t i = 0; i < kPosts; ++i) {
    const trade::PostId from = static_cast<trade::PostId>(i + 1);
    const trade::PostId to = static_cast<trade::PostId>((i + 1) % kPosts + 1);
    graph.add_edge(from, to, static_cast<std::uint32_t>(1 + i % 5));
  }

  trade::TradeSystem system(trade::TradeSystem::Config{0.0f, 0.95f});
  system.set_seed(20261213);

  for (std::size_t i = 0; i < kCaravans; ++i) {
    const trade::PostId from = static_cast<trade::PostId>(1 + i % kPosts);
    const trade::PostId to = static_cast<trade::PostId>(1 + (i * 7u + 3u) % kPosts);
    const std::uint32_t id =
        system.schedule_caravan(static_cast<trade::CaravanKind>(i % 3u),
                                static_cast<nd::FactionId>(i % 9u), graph, from, to, 0);
    if (id == 0u) {
      return false; // ring is connected; an unreachable post would be a bug
    }
    system.add_cargo(id, make_stack(static_cast<nd::DefId>(1 + i % 16), 4));
  }

  nd::Tick now = 0;
  for (int day = 0; day < kWarmupDays; ++day) {
    now += trade::kTradeTicksPerDay;
    system.advance_day(now);
  }

  std::vector<double> samples;
  samples.reserve(kDays);
  for (int day = 0; day < kDays; ++day) {
    now += trade::kTradeTicksPerDay;
    const Clock::time_point start = Clock::now();
    system.advance_day(now);
    samples.push_back(millis(Clock::now() - start));
  }

  std::sort(samples.begin(), samples.end());
  const double p95 = samples[(samples.size() * 95) / 100];
  std::printf(
      "trade_perf: graph schedule %zu caravans / %zu posts, p95 %.4f ms/day (budget %.2f)\n",
      kCaravans, kPosts, p95, kBudgetMsPerDay);
  return p95 <= kBudgetMsPerDay;
}

} // namespace

int main() {
  constexpr std::size_t kCaravans = 1000;
  constexpr int kWarmupDays = 20;
  constexpr int kDays = 200;
#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  constexpr double kBudgetMsPerDay = 4.0; // sanitizers: бюджет ослаблен
#else
  // Acceptance — 0.2 мс на разгруженной машине. M47-CI-PERF: повторные
  // прогоны Debug дают p95 0.057–0.065 мс (max <= 0.15 мс), поэтому Debug-порог
  // возвращён с 0.3 к acceptance 0.2; запас на шум раннера остаётся > 2x.
  // В Release (NDEBUG) — тот же 0.2 мс.
  constexpr double kBudgetMsPerDay = 0.2;
#endif

  trade::TradeSystem system(trade::TradeSystem::Config{0.0f, 0.95f});
  system.set_seed(20261213);

  for (std::size_t i = 0; i < kCaravans; ++i) {
    trade::TradeRoute route;
    route.origin_post = 1;
    route.destination_post = 2;
    route.distance = static_cast<std::uint32_t>(1 + i % 32);
    route.days = static_cast<std::uint32_t>(100 + i % 200); // 100..299 дней
    route.origin = nd::Vec3i{0, 0, 0};
    route.destination = nd::Vec3i{static_cast<std::int16_t>(route.distance), 0, 0};

    const std::uint32_t id = system.spawn_caravan(static_cast<trade::CaravanKind>(i % 3u),
                                                  static_cast<nd::FactionId>(i % 9u), route, 0);
    system.add_cargo(id, make_stack(static_cast<nd::DefId>(1 + i % 16), 4));

    // Каждый второй караван везёт контракт на 1 единицу любого товара — это
    // добавляет одно списание на прибытии, но не меняет порядок стоимости.
    if (i % 2 == 0) {
      trade::TradeContract contract;
      contract.kind = nd::ContractKind::Delivery;
      contract.faction = static_cast<nd::FactionId>(i % 9u);
      contract.required = 1;
      const std::uint32_t contract_id = system.add_contract(contract);
      system.link_contract(id, contract_id);
    }
  }

  nd::Tick now = 0;
  for (int day = 0; day < kWarmupDays; ++day) {
    now += trade::kTradeTicksPerDay;
    system.advance_day(now);
  }

  std::vector<double> samples;
  samples.reserve(kDays);
  for (int day = 0; day < kDays; ++day) {
    now += trade::kTradeTicksPerDay;
    const Clock::time_point start = Clock::now();
    system.advance_day(now);
    samples.push_back(millis(Clock::now() - start));
  }

  std::sort(samples.begin(), samples.end());
  const std::size_t p50_index = samples.size() / 2;
  const std::size_t p95_index = (samples.size() * 95) / 100;
  const double p50 = samples[p50_index];
  const double p95 = samples[p95_index];
  const double worst = samples.back();

  std::printf(
      "trade_perf: %zu caravans, %d days, p50 %.4f ms, p95 %.4f ms, max %.4f ms (budget %.2f "
      "ms/day)\n",
      kCaravans, kDays, p50, p95, worst, kBudgetMsPerDay);

  if (p95 > kBudgetMsPerDay) {
    std::printf("trade_perf: FAIL p95 %.4f ms > %.2f ms\n", p95, kBudgetMsPerDay);
    return 1;
  }

  if (!graph_schedule_scenario()) {
    std::printf("trade_perf: FAIL graph schedule scenario\n");
    return 1;
  }

  std::printf("trade_perf: ok\n");
  return 0;
}
