// tests/industry/power/test_power_grid.cpp — тесты задачи M6-POWER-01.
//
// Зона: tests/industry/power/** (AGENTS.md §2).
//
// Что проверяем (docs/SPEC.md §10.4):
//   * генератор + потребитель: доступная мощность, дефицит и brownout;
//   * батарея: заряд из профицита, разряд в дефицит, capacity_j/max_*_w;
//   * приоритеты: при дефиците низкий приоритет отключается первым;
//   * изоляция сетей, кабели-мосты и разделение сети при удалении узла;
//   * PowerSystem: станок получает state=2 без питания и восстанавливается;
//   * 1000 узлов: шаг 4 Гц укладывается в бюджет (Release 2 мс, Debug 10 мс).

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numeric>
#include <vector>

#include "contracts/industry.hpp"
#include "power_grid.hpp"
#include "power_system.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

bool near(float a, float b, float epsilon = 1e-3f) {
  return std::fabs(a - b) <= epsilon;
}

struct Fixture {
  entt::registry registry;
  nd::PowerGrid::Impl impl{registry};
  nd::PowerGrid grid{&impl};
  std::vector<nd::EntityId> entities;

  nd::EntityId make_node(nd::PowerNodeKind kind, nd::Vec3i pos, float capacity_j = 0.0f,
                         float max_charge_w = 0.0f, float max_discharge_w = 0.0f,
                         float charge_j = 0.0f, std::uint8_t priority = 3) {
    const nd::EntityId e = registry.create();
    nd::PowerNode node;
    node.kind = kind;
    node.pos = pos;
    node.capacity_j = capacity_j;
    node.max_charge_w = max_charge_w;
    node.max_discharge_w = max_discharge_w;
    node.charge_j = charge_j;
    node.priority = priority;
    registry.emplace<nd::PowerNode>(e, node);
    grid.add_node(e);
    entities.push_back(e);
    return e;
  }

  nd::EntityId make_consumer(nd::Vec3i pos, float demand_w, std::uint8_t priority) {
    const nd::EntityId e = registry.create();
    impl.add_consumer(e, pos, demand_w, priority);
    entities.push_back(e);
    return e;
  }

  const nd::PowerNode& component(nd::EntityId e) {
    return registry.get<nd::PowerNode>(e);
  }
};

} // namespace

TEST_CASE("power: generator serves consumer and reports deficit", "[power]") {
  Fixture f;
  f.make_node(nd::PowerNodeKind::Generator, {0, 0, 0}, 0.0f, 0.0f, 100.0f);
  const nd::EntityId c1 = f.make_consumer({2, 0, 0}, 60.0f, 3);

  f.grid.update(nd::kPowerTickSeconds);

  const nd::PowerConsumerInfo* info1 = f.impl.consumer(c1);
  REQUIRE(info1 != nullptr);
  CHECK(info1->powered);
  CHECK(near(info1->served_w, 60.0f));
  CHECK(near(f.grid.available_at({1, 0, 0}), 40.0f));

  const nd::EntityId c2 = f.make_consumer({3, 0, 0}, 200.0f, 5);
  f.grid.update(nd::kPowerTickSeconds);

  const nd::PowerConsumerInfo* info2 = f.impl.consumer(c2);
  REQUIRE(info2 != nullptr);
  CHECK_FALSE(info2->powered);
  CHECK(near(info2->served_w, 40.0f));
  CHECK(near(f.grid.available_at({1, 0, 0}), 0.0f));
}

TEST_CASE("power: battery charges from surplus and discharges into deficit", "[power]") {
  Fixture f;
  const nd::EntityId generator =
      f.make_node(nd::PowerNodeKind::Generator, {0, 0, 0}, 0.0f, 0.0f, 100.0f);
  const nd::EntityId battery =
      f.make_node(nd::PowerNodeKind::Battery, {1, 0, 0}, 1000.0f, 50.0f, 40.0f, 0.0f);
  const nd::EntityId consumer = f.make_consumer({2, 0, 0}, 20.0f, 3);

  f.grid.update(nd::kPowerTickSeconds);

  // Профицит 80 Вт, но вход батареи ограничен 50 Вт -> +12.5 Дж за 0.25 с.
  CHECK(near(f.component(battery).charge_j, 12.5f));
  CHECK(near(f.component(battery).capacity_j, 1000.0f));
  CHECK(near(f.component(battery).max_charge_w, 50.0f));
  CHECK(near(f.component(battery).max_discharge_w, 40.0f));

  f.grid.remove_node(generator);
  f.impl.set_consumer_demand(consumer, 150.0f);
  f.grid.update(nd::kPowerTickSeconds);

  // Разряд ограничен 40 Вт -> -10 Дж, заряд 2.5 Дж; 150 Вт не покрыть.
  CHECK(near(f.component(battery).charge_j, 2.5f));
  const nd::PowerConsumerInfo* info = f.impl.consumer(consumer);
  REQUIRE(info != nullptr);
  CHECK(near(info->served_w, 40.0f));
  CHECK_FALSE(info->powered);
}

TEST_CASE("power: solar generation follows the hour of day", "[power]") {
  // Профиль часа проверяем напрямую: 0 до рассвета/после заката, синус днём.
  CHECK(near(nd::solar_generation_factor(0.0f), 0.0f));
  CHECK(near(nd::solar_generation_factor(5.9f), 0.0f));
  CHECK(near(nd::solar_generation_factor(6.0f), 0.0f));
  CHECK(near(nd::solar_generation_factor(18.0f), 0.0f));
  CHECK(near(nd::solar_generation_factor(23.0f), 0.0f));
  CHECK(near(nd::solar_generation_factor(12.0f), 1.0f));
  CHECK(near(nd::solar_generation_factor(9.0f), 0.70710678f, 1e-3f));
  CHECK(near(nd::solar_generation_factor(15.0f), 0.70710678f, 1e-3f));
  // Ветер ночью не обнуляется, но фактор ограничен [0,1].
  CHECK(nd::wind_generation_factor(0.0f) > 0.0f);
  CHECK(nd::wind_generation_factor(0.0f) <= 1.0f);

  Fixture f;
  const nd::EntityId solar =
      f.make_node(nd::PowerNodeKind::Generator, {0, 0, 0}, 0.0f, 0.0f, 100.0f);
  f.impl.set_generator_profile(solar, nd::GeneratorProfile::Solar);

  f.impl.set_time_of_day(12.0f);
  f.grid.update(nd::kPowerTickSeconds);
  CHECK(near(f.grid.available_at({0, 0, 0}), 100.0f));

  f.impl.set_time_of_day(0.0f);
  f.grid.update(nd::kPowerTickSeconds);
  CHECK(near(f.grid.available_at({0, 0, 0}), 0.0f));

  f.impl.set_time_of_day(9.0f);
  f.grid.update(nd::kPowerTickSeconds);
  CHECK(near(f.grid.available_at({0, 0, 0}), 100.0f * 0.70710678f, 0.1f));

  // Constant-генератор не зависит от времени и сохраняет старое поведение.
  const nd::EntityId diesel =
      f.make_node(nd::PowerNodeKind::Generator, {20, 0, 0}, 0.0f, 0.0f, 80.0f);
  f.impl.set_time_of_day(0.0f);
  f.grid.update(nd::kPowerTickSeconds);
  CHECK(f.impl.generator_profile(diesel) == nd::GeneratorProfile::Constant);
  CHECK(near(f.grid.available_at({20, 0, 0}), 80.0f));
}

TEST_CASE("power: night solar deficit keeps high priority and drains battery", "[power]") {
  Fixture f;
  const nd::EntityId solar =
      f.make_node(nd::PowerNodeKind::Generator, {0, 0, 0}, 0.0f, 0.0f, 100.0f);
  f.impl.set_generator_profile(solar, nd::GeneratorProfile::Solar);
  const nd::EntityId battery =
      f.make_node(nd::PowerNodeKind::Battery, {1, 0, 0}, 1000.0f, 50.0f, 40.0f, 20.0f);
  const nd::EntityId high = f.make_consumer({2, 0, 0}, 30.0f, 1);
  const nd::EntityId low = f.make_consumer({3, 0, 0}, 30.0f, 5);

  f.impl.set_time_of_day(0.0f); // ночь: солнечная генерация 0
  f.grid.update(nd::kPowerTickSeconds);

  // Разряд ограничен 40 Вт: высокий приоритет обслужен полностью, низкий — 10 Вт.
  const nd::PowerConsumerInfo* high_info = f.impl.consumer(high);
  const nd::PowerConsumerInfo* low_info = f.impl.consumer(low);
  REQUIRE(high_info != nullptr);
  REQUIRE(low_info != nullptr);
  CHECK(high_info->powered);
  CHECK_FALSE(low_info->powered);
  CHECK(near(low_info->served_w, 10.0f));
  // Батарея отдала 40 Вт * 0.25 с = 10 Дж: 20 -> 10.
  CHECK(near(f.component(battery).charge_j, 10.0f));
}

TEST_CASE("power: battery never exceeds capacity while charging", "[power]") {
  Fixture f;
  f.make_node(nd::PowerNodeKind::Generator, {0, 0, 0}, 0.0f, 0.0f, 1000.0f);
  const nd::EntityId battery =
      f.make_node(nd::PowerNodeKind::Battery, {1, 0, 0}, 5.0f, 1000.0f, 1000.0f, 0.0f);

  for (int i = 0; i < 10; ++i) {
    f.grid.update(nd::kPowerTickSeconds);
    CHECK(f.component(battery).charge_j <= 5.0f);
  }
  // 5 Дж при запасе 5 Дж и dt 0.25 с — ровно capacity, дальше профицит теряется.
  CHECK(near(f.component(battery).charge_j, 5.0f));

  // Разряд не уводит заряд ниже нуля.
  f.grid.remove_node(f.entities.front());
  f.impl.add_consumer(f.registry.create(), {2, 0, 0}, 1000.0f, 1);
  for (int i = 0; i < 40; ++i) {
    f.grid.update(nd::kPowerTickSeconds);
    CHECK(f.component(battery).charge_j >= 0.0f);
  }
  CHECK(near(f.component(battery).charge_j, 0.0f));
}

TEST_CASE("power: system forwards time of day to the grid", "[power]") {
  entt::registry registry;
  nd::PowerSystem system(registry);

  const nd::EntityId solar = registry.create();
  nd::PowerNode node;
  node.kind = nd::PowerNodeKind::Generator;
  node.pos = {0, 0, 0};
  node.max_discharge_w = 100.0f;
  registry.emplace<nd::PowerNode>(solar, node);
  system.grid().add_node(solar);
  system.set_generator_profile(solar, nd::GeneratorProfile::Solar);

  const nd::EntityId consumer = registry.create();
  nd::Machine machine;
  machine.power_draw_w = 50.0f;
  machine.state = 1;
  registry.emplace<nd::Machine>(consumer, machine);
  system.add_machine(consumer, {1, 0, 0});

  system.set_time_of_day(12.0f);
  CHECK(near(system.time_of_day(), 12.0f));
  system.step();
  // Днём питания хватает: система не трогает чужое рабочее состояние (1).
  CHECK(registry.get<nd::Machine>(consumer).state == 1);
  CHECK(near(system.report().generation_w, 100.0f));

  system.set_time_of_day(0.0f); // ночь
  system.step();
  CHECK(near(system.report().generation_w, 0.0f));
  CHECK(registry.get<nd::Machine>(consumer).state == 2);

  system.set_time_of_day(12.0f); // снова день
  system.step();
  CHECK(registry.get<nd::Machine>(consumer).state == 0); // питание вернулось
}

TEST_CASE("power: brownout drops low priority consumers first", "[power]") {
  Fixture f;
  f.make_node(nd::PowerNodeKind::Generator, {0, 0, 0}, 0.0f, 0.0f, 100.0f);
  const nd::EntityId high = f.make_consumer({1, 0, 0}, 100.0f, 1);
  const nd::EntityId low = f.make_consumer({2, 0, 0}, 50.0f, 5);

  f.grid.update(nd::kPowerTickSeconds);

  const nd::PowerConsumerInfo* high_info = f.impl.consumer(high);
  const nd::PowerConsumerInfo* low_info = f.impl.consumer(low);
  REQUIRE(high_info != nullptr);
  REQUIRE(low_info != nullptr);
  CHECK(high_info->powered);
  CHECK_FALSE(low_info->powered);
  CHECK(near(low_info->served_w, 0.0f));
  CHECK(near(f.grid.available_at({1, 0, 0}), 0.0f));
}

TEST_CASE("power: networks are isolated and cables bridge them", "[power]") {
  Fixture f;
  const nd::EntityId a = f.make_node(nd::PowerNodeKind::Generator, {0, 0, 0}, 0.0f, 0.0f, 100.0f);
  const nd::EntityId b = f.make_node(nd::PowerNodeKind::Generator, {100, 0, 0}, 0.0f, 0.0f, 10.0f);
  const nd::EntityId consumer = f.make_consumer({101, 0, 0}, 50.0f, 2);

  f.grid.update(nd::kPowerTickSeconds);

  CHECK(f.impl.node_network(a) != f.impl.node_network(b));
  CHECK(f.impl.network_count() == 2);
  const nd::PowerConsumerInfo* info = f.impl.consumer(consumer);
  REQUIRE(info != nullptr);
  CHECK(near(info->served_w, 10.0f));
  CHECK_FALSE(info->powered);
  CHECK(near(f.grid.available_at({1, 0, 0}), 100.0f));
  CHECK(near(f.grid.available_at({101, 0, 0}), 0.0f));

  f.impl.add_cable(a, b);
  f.grid.update(nd::kPowerTickSeconds);

  CHECK(f.impl.node_network(a) == f.impl.node_network(b));
  CHECK(f.impl.network_count() == 1);
  CHECK(near(f.grid.available_at({101, 0, 0}), 60.0f));
}

TEST_CASE("power: removing a node splits the network", "[power]") {
  Fixture f;
  const nd::EntityId a = f.make_node(nd::PowerNodeKind::Generator, {0, 0, 0}, 0.0f, 0.0f, 100.0f);
  const nd::EntityId middle =
      f.make_node(nd::PowerNodeKind::Substation, {5, 0, 0}, 0.0f, 0.0f, 50.0f);
  const nd::EntityId c = f.make_node(nd::PowerNodeKind::Generator, {10, 0, 0}, 0.0f, 0.0f, 100.0f);

  f.grid.update(nd::kPowerTickSeconds);
  CHECK(f.impl.network_count() == 1);

  f.grid.remove_node(middle);
  f.grid.update(nd::kPowerTickSeconds);

  CHECK(f.impl.node_count() == 2);
  CHECK(f.impl.network_count() == 2);
  CHECK(f.impl.node_network(a) != f.impl.node_network(c));
  CHECK(near(f.grid.available_at({0, 0, 0}), 100.0f));
  CHECK(near(f.grid.available_at({10, 0, 0}), 100.0f));
}

TEST_CASE("power: default handle is inert", "[power]") {
  nd::PowerGrid empty;
  empty.add_node(nd::kNoEntity);
  empty.update(nd::kPowerTickSeconds);
  CHECK(near(empty.available_at({0, 0, 0}), 0.0f));
  empty.remove_node(nd::kNoEntity);
  empty.rebuild_links();
}

TEST_CASE("power: system blocks unpowered machine and restores it", "[power]") {
  entt::registry registry;
  nd::PowerSystem system(registry);

  const nd::EntityId generator = registry.create();
  nd::PowerNode node;
  node.kind = nd::PowerNodeKind::Generator;
  node.pos = {0, 0, 0};
  node.max_discharge_w = 100.0f;
  registry.emplace<nd::PowerNode>(generator, node);
  system.grid().add_node(generator);

  const nd::EntityId machine_entity = registry.create();
  nd::Machine machine;
  machine.power_draw_w = 150.0f;
  machine.state = 1;
  registry.emplace<nd::Machine>(machine_entity, machine);
  system.add_machine(machine_entity, {1, 0, 0});

  system.step();

  CHECK(registry.get<nd::Machine>(machine_entity).state == 2);
  CHECK(system.report().brownouts == 1);
  CHECK(near(system.report().unserved_w, 50.0f));

  const nd::EntityId generator2 = registry.create();
  node.pos = {2, 0, 0};
  registry.emplace<nd::PowerNode>(generator2, node);
  system.grid().add_node(generator2);

  system.step();

  CHECK(registry.get<nd::Machine>(machine_entity).state == 0);
  CHECK(system.report().brownouts == 0);
  CHECK(near(system.report().unserved_w, 0.0f));
}

TEST_CASE("power: 1000 nodes meet the 4 Hz budget", "[power]") {
  entt::registry registry;
  nd::PowerGrid::Impl impl(registry);
  nd::PowerGrid grid(&impl);

  for (int i = 0; i < 1000; ++i) {
    const nd::EntityId e = registry.create();
    nd::PowerNode node;
    node.kind = nd::PowerNodeKind::Generator;
    node.pos = {static_cast<std::int16_t>((i % 32) * 5), static_cast<std::int16_t>((i / 32) * 5),
                0};
    node.max_discharge_w = 100.0f;
    registry.emplace<nd::PowerNode>(e, node);
    grid.add_node(e);
  }

  for (int i = 0; i < 400; ++i) {
    const nd::EntityId e = registry.create();
    impl.add_consumer(
        e, {static_cast<std::int16_t>((i % 20) * 5), static_cast<std::int16_t>((i / 20) * 5), 0},
        5.0f, static_cast<std::uint8_t>(1 + (i % 5)));
  }

  grid.rebuild_links();
  grid.update(nd::kPowerTickSeconds); // прогрев: приоритетный порядок собран

  std::vector<double> samples;
  samples.reserve(200);
  for (int i = 0; i < 200; ++i) {
    const auto start = std::chrono::steady_clock::now();
    grid.update(nd::kPowerTickSeconds);
    const auto end = std::chrono::steady_clock::now();
    samples.push_back(std::chrono::duration<double, std::milli>(end - start).count());
  }

  std::sort(samples.begin(), samples.end());
  const double mean =
      std::accumulate(samples.begin(), samples.end(), 0.0) / static_cast<double>(samples.size());
  const double p95 = samples[static_cast<std::size_t>(samples.size() * 95 / 100)];

#if defined(NDEBUG)
  constexpr double kBudgetMs = 2.0;
#else
  constexpr double kBudgetMs = 10.0;
#endif

  std::printf("[power] 1000 nodes: mean %.4f ms, p95 %.4f ms (budget %.1f ms)\n", mean, p95,
              kBudgetMs);
  CHECK(p95 < kBudgetMs);
}
