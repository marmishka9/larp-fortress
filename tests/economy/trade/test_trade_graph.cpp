// tests/economy/trade/test_trade_graph.cpp — тесты задачи M8-TRADE-03.
//
// Зона: tests/economy/trade/** (AGENTS.md §2).
//
// Покрытие:
//   * граф постов: кратчайший путь детерминирован, tie-break по PostId,
//     дистанции от источника корректны;
//   * в графе нет отрицательных весов: distance == 0, self-loop и неизвестный
//     пост отвергаются, а one-way дорога не даёт обратного пути;
//   * расписание не создаёт два каравана в одном посте: ETA сдвигается на
//     целые слоты `arrival_slot_ticks`, сдвиг виден в `schedule_delay_ticks`;
//   * изменение маршрута переназначает ETA от текущего момента и пишет событие
//     Rerouted; прибывший караван уже не переназначается;
//   * graph.route() заполняет концы дороги и distance для TradeRoute.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "trade.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace trade = nd::trade;

using trade::CaravanKind;
using trade::PostId;
using trade::TradeGraph;
using trade::TradePath;
using trade::TradeRoute;
using trade::TradeSystem;

namespace {

// 1 --5-- 2 --3-- 3 и длинная дорога 1 --20-- 3. Кратчайший 1 -> 3 идёт
// через 2 и равен 8.
TradeGraph make_line_graph() {
  TradeGraph graph;
  const PostId a = graph.add_post(nd::Vec3i{0, 0, 0}, 1);
  const PostId b = graph.add_post(nd::Vec3i{5, 0, 0}, 2);
  const PostId c = graph.add_post(nd::Vec3i{8, 0, 0}, 3);
  graph.add_edge(a, b, 5);
  graph.add_edge(b, c, 3);
  graph.add_edge(a, c, 20);
  return graph;
}

} // namespace

TEST_CASE("economy_trade: graph shortest path is deterministic", "[economy_trade]") {
  const TradeGraph graph = make_line_graph();
  REQUIRE(graph.post_count() == 3u);
  REQUIRE(graph.edge_count() == 6u); // три двусторонние дороги -> 6 рёбер

  const TradePath path = graph.shortest_path(1, 3);
  REQUIRE(path.reachable());
  REQUIRE(path.distance == 8u);
  REQUIRE(path.posts.size() == 3u);
  REQUIRE(path.posts[0] == 1u);
  REQUIRE(path.posts[1] == 2u);
  REQUIRE(path.posts[2] == 3u);

  // Повторный вызов даёт тот же путь и ту же длину (нет зависимости от порядка).
  const TradePath again = graph.shortest_path(1, 3);
  REQUIRE(again.posts == path.posts);
  REQUIRE(again.distance == path.distance);

  // Путь в себя — один пост, нулевая длина.
  const TradePath self = graph.shortest_path(2, 2);
  REQUIRE(self.reachable());
  REQUIRE(self.distance == 0u);
  REQUIRE(self.posts.size() == 1u);

  // Дистанции от поста 1 индексируются PostId (0 не используется).
  const std::vector<std::uint32_t> dist = graph.shortest_distances(1);
  REQUIRE(dist.size() == graph.post_count() + 1);
  REQUIRE(dist[0] == trade::kUnreachableDistance);
  REQUIRE(dist[1] == 0u);
  REQUIRE(dist[2] == 5u);
  REQUIRE(dist[3] == 8u);

  // Нет пути к несуществующему посту.
  REQUIRE_FALSE(graph.shortest_path(1, 99).reachable());
  REQUIRE(graph.post(99) == nullptr);
}

TEST_CASE("economy_trade: graph has no negative or zero weights", "[economy_trade]") {
  TradeGraph graph;
  const PostId a = graph.add_post(nd::Vec3i{0, 0, 0});
  const PostId b = graph.add_post(nd::Vec3i{1, 0, 0});

  REQUIRE_FALSE(graph.add_edge(a, b, 0));  // нулевой вес отвергается
  REQUIRE_FALSE(graph.add_edge(a, a, 4));  // self-loop
  REQUIRE_FALSE(graph.add_edge(a, 99, 1)); // неизвестный пост
  REQUIRE(graph.edge_count() == 0u);
  REQUIRE_FALSE(graph.shortest_path(a, b).reachable());

  // One-way дорога: обратного пути нет.
  REQUIRE(graph.add_edge(a, b, 7, false));
  REQUIRE(graph.edge_count() == 1u);
  REQUIRE(graph.shortest_path(a, b).distance == 7u);
  REQUIRE_FALSE(graph.shortest_path(b, a).reachable());
}

TEST_CASE("economy_trade: schedule spreads arrivals at one post", "[economy_trade]") {
  TradeGraph graph = make_line_graph();
  TradeSystem system(TradeSystem::Config{0.0f, 0.95f});

  const std::uint32_t first = system.schedule_caravan(CaravanKind::Pack, 1, graph, 1, 3, 0);
  const std::uint32_t second = system.schedule_caravan(CaravanKind::Pack, 1, graph, 1, 3, 0);
  const std::uint32_t third = system.schedule_caravan(CaravanKind::Pack, 1, graph, 1, 3, 0);
  REQUIRE(first != 0u);
  REQUIRE(second != 0u);
  REQUIRE(third != 0u);
  REQUIRE(system.caravan_count() == 3u);

  // Кратчайший путь 8 клеток; Pack (travel_factor 1.0) -> 8 дней.
  const nd::Tick day = trade::kTradeTicksPerDay;
  REQUIRE(system.caravan(first)->route.distance == 8u);
  REQUIRE(system.caravan(first)->eta_tick == 8u * day);
  REQUIRE(system.caravan(second)->eta_tick == 9u * day);
  REQUIRE(system.caravan(third)->eta_tick == 10u * day);

  REQUIRE(system.caravan(first)->schedule_delay_ticks == 0u);
  REQUIRE(system.caravan(second)->schedule_delay_ticks == day);
  REQUIRE(system.caravan(third)->schedule_delay_ticks == 2u * day);

  // Три прибытия в один пост — три разных тика; следующая бронь ещё позже.
  REQUIRE(system.caravan(first)->eta_tick != system.caravan(second)->eta_tick);
  REQUIRE(system.caravan(second)->eta_tick != system.caravan(third)->eta_tick);
  REQUIRE(system.next_free_arrival(3) == 11u * day);

  // Недостижимый пост: караван не создаётся.
  const PostId isolated = graph.add_post(nd::Vec3i{100, 0, 0});
  REQUIRE(system.schedule_caravan(CaravanKind::Pack, 1, graph, 1, isolated, 0) == 0u);
  REQUIRE(system.caravan_count() == 3u);
}

TEST_CASE("economy_trade: reroute reassigns ETA", "[economy_trade]") {
  TradeSystem system(TradeSystem::Config{0.0f, 0.95f});

  TradeRoute route;
  route.origin_post = 1;
  route.destination_post = 2;
  route.distance = 2;
  const std::uint32_t id = system.spawn_caravan(CaravanKind::Pack, 1, route, 0);
  REQUIRE(system.caravan(id)->eta_tick == 2u * trade::kTradeTicksPerDay);

  // На день 1 маршрут удлиняется: ETA = now + новая длина.
  TradeRoute longer = route;
  longer.distance = 5;
  const nd::Tick now = trade::kTradeTicksPerDay;
  REQUIRE(system.reroute_caravan(id, longer, now));
  REQUIRE(system.caravan(id)->planned_days == 5u);
  REQUIRE(system.caravan(id)->depart_tick == now);
  REQUIRE(system.caravan(id)->eta_tick == now + 5u * trade::kTradeTicksPerDay);
  REQUIRE(system.caravan(id)->schedule_delay_ticks == 0u);

  bool rerouted_event = false;
  for (const trade::TradeEvent& event : system.events()) {
    if (event.kind == trade::TradeEventKind::Rerouted) {
      rerouted_event = true;
    }
  }
  REQUIRE(rerouted_event);

  // Прибывший караван уже не переназначается.
  system.advance_day(system.caravan(id)->eta_tick);
  REQUIRE(system.caravan(id)->status != trade::CaravanStatus::EnRoute);
  REQUIRE_FALSE(system.reroute_caravan(id, route, 100u * trade::kTradeTicksPerDay));
  REQUIRE_FALSE(system.reroute_caravan(999u, route, now));
}

TEST_CASE("economy_trade: graph route fills endpoints and distance", "[economy_trade]") {
  const TradeGraph graph = make_line_graph();

  TradeRoute route;
  REQUIRE(graph.route(1, 3, route));
  REQUIRE(route.origin_post == 1u);
  REQUIRE(route.destination_post == 3u);
  REQUIRE(route.distance == 8u);
  REQUIRE(route.origin.x == 0);
  REQUIRE(route.destination.x == 8);
  REQUIRE(route.days == 0u);

  // Явный срок пробрасывается как есть.
  TradeRoute timed;
  REQUIRE(graph.route(1, 3, timed, 3));
  REQUIRE(timed.days == 3u);

  REQUIRE_FALSE(graph.route(1, 99, route));
}
