// tests/industry/logic/test_logic.cpp — тесты задачи M6-LOGIC-01.
//
// Зона: tests/industry/logic/** (AGENTS.md §2).
//
// Что проверяем (docs/SPEC.md §10.6):
//   * цепочка constant+arithmetic -> decider -> actuator;
//   * селектор (first/last/max/min/sum/count);
//   * датчик бака управляет насосом, датчик времени и внешний источник;
//   * цикл сигналов не вешает сеть; отсутствующий сигнал читается как 0;
//   * intern идемпотентен, set/get/имя сигнала;
//   * LogicSystem: шаг 4 Гц с накоплением dt и статистика;
//   * 1000 узлов укладываются в бюджет 4 Гц (Release 2 мс, Debug 10 мс).

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <numeric>
#include <string_view>
#include <vector>

#include "contracts/industry.hpp"
#include "logic.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

struct Fixture {
  nd::SignalNetwork::Impl impl;
  nd::SignalNetwork net{&impl};

  nd::SignalId sig(std::string_view name) {
    return net.intern(name);
  }
};

std::int32_t read_energy(void* context) {
  return *static_cast<std::int32_t*>(context);
}

} // namespace

TEST_CASE("logic: constant+arithmetic -> decider -> actuator", "[logic]") {
  Fixture f;

  const nd::SignalId a = f.sig("a");
  const nd::SignalId b = f.sig("b");
  const nd::SignalId sum = f.sig("sum");
  const nd::SignalId on = f.sig("on");
  REQUIRE(a != nd::kNoSignal);
  REQUIRE(b != nd::kNoSignal);
  REQUIRE(sum != nd::kNoSignal);
  REQUIRE(on != nd::kNoSignal);

  const nd::LogicNodeId ca = f.impl.add_constant(a, 5);
  const nd::LogicNodeId cb = f.impl.add_constant(b, 3);
  const nd::LogicNodeId adder = f.impl.add_arithmetic(sum, a, b, nd::ArithmeticOp::Add);
  const nd::LogicNodeId decider =
      f.impl.add_decider(on, sum, nd::kNoSignal, nd::DeciderOp::GreaterEqual, 8);
  const nd::LogicNodeId pump = f.impl.add_actuator(nd::ActuatorKind::Pump, on);

  CHECK(f.impl.add_wire(ca, adder));
  CHECK(f.impl.add_wire(cb, adder));
  CHECK(f.impl.add_wire(adder, decider));
  CHECK(f.impl.add_wire(decider, pump));
  // Дубликат провода не добавляется.
  CHECK_FALSE(f.impl.add_wire(ca, adder));

  f.net.update(nd::kLogicTickSeconds);

  CHECK(f.net.get_signal(a) == 5);
  CHECK(f.net.get_signal(b) == 3);
  CHECK(f.net.get_signal(sum) == 8);
  CHECK(f.net.get_signal(on) == 1);
  CHECK(f.impl.actuator_active(pump));
  CHECK(f.impl.stats().nodes == 5);
  CHECK(f.impl.stats().combinators == 4);
  CHECK(f.impl.stats().actuators == 1);
  CHECK(f.impl.stats().wires == 4);

  nd::LogicNode* constant = f.impl.node(ca);
  REQUIRE(constant != nullptr);
  constant->constant = 2;

  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(sum) == 5);
  CHECK(f.net.get_signal(on) == 0);
  CHECK_FALSE(f.impl.actuator_active(pump));
}

TEST_CASE("logic: selector modes", "[logic]") {
  Fixture f;

  const nd::SignalId s1 = f.sig("s1");
  const nd::SignalId s2 = f.sig("s2");
  const nd::SignalId s3 = f.sig("s3");
  const nd::SignalId out = f.sig("out");
  REQUIRE(s1 != nd::kNoSignal);
  REQUIRE(out != nd::kNoSignal);

  const nd::LogicNodeId c1 = f.impl.add_constant(s1, 1);
  const nd::LogicNodeId c2 = f.impl.add_constant(s2, 7);
  const nd::LogicNodeId c3 = f.impl.add_constant(s3, 3);
  const nd::LogicNodeId selector = f.impl.add_selector(out, {s1, s2, s3}, nd::SelectorMode::Max);
  REQUIRE(selector != nd::kInvalidLogicNode);
  CHECK(f.impl.add_wire(c1, selector));
  CHECK(f.impl.add_wire(c2, selector));
  CHECK(f.impl.add_wire(c3, selector));

  nd::LogicNode* node = f.impl.node(selector);
  REQUIRE(node != nullptr);

  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(out) == 7);

  node->selector_mode = nd::SelectorMode::Min;
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(out) == 1);

  node->selector_mode = nd::SelectorMode::Sum;
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(out) == 11);

  node->selector_mode = nd::SelectorMode::Count;
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(out) == 3);

  node->selector_mode = nd::SelectorMode::First;
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(out) == 1);

  node->selector_mode = nd::SelectorMode::Last;
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(out) == 3);
}

TEST_CASE("logic: tank sensor drives pump", "[logic]") {
  Fixture f;

  const nd::SignalId tank = f.sig("tank");
  const nd::SignalId clock_signal = f.sig("clock");
  const nd::SignalId energy_signal = f.sig("energy");
  REQUIRE(tank != nd::kNoSignal);

  const nd::LogicNodeId sensor = f.impl.add_sensor(tank, nd::SensorKind::Tank);
  const nd::LogicNodeId pump = f.impl.add_actuator(nd::ActuatorKind::Pump, tank);
  CHECK(f.impl.add_wire(sensor, pump));

  CHECK(f.impl.set_sensor_value(sensor, 75));
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(tank) == 75);
  CHECK(f.impl.actuator_active(pump));

  CHECK(f.impl.set_sensor_value(sensor, 0));
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(tank) == 0);
  CHECK_FALSE(f.impl.actuator_active(pump));

  const nd::LogicNodeId lamp = f.impl.add_actuator(nd::ActuatorKind::Lamp, tank, 10);
  CHECK(f.impl.add_wire(sensor, lamp));
  CHECK(f.impl.set_sensor_value(sensor, 5));
  f.impl.update(nd::kLogicTickSeconds);
  CHECK_FALSE(f.impl.actuator_active(lamp));
  CHECK(f.impl.set_sensor_value(sensor, 11));
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.impl.actuator_active(lamp));

  // Датчик времени берёт значение из мира, если внешнего источника нет.
  const nd::LogicNodeId time_sensor = f.impl.add_sensor(clock_signal, nd::SensorKind::Time);
  f.impl.set_world_time(1234);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(clock_signal) == 1234);
  CHECK(time_sensor != nd::kInvalidLogicNode);

  // Внешний источник (например, энергосеть) имеет приоритет над значением.
  std::int32_t energy = 42;
  const nd::LogicNodeId energy_sensor = f.impl.add_sensor(energy_signal, nd::SensorKind::Energy,
                                                          nd::SensorSource{&read_energy, &energy});
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(energy_signal) == 42);
  energy = 7;
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(energy_signal) == 7);
  CHECK(energy_sensor != nd::kInvalidLogicNode);
}

TEST_CASE("logic: signal cycle terminates and missing signal is zero", "[logic]") {
  Fixture f;

  const nd::SignalId x = f.sig("x");
  const nd::SignalId y = f.sig("y");
  const nd::SignalId missing = f.sig("missing");
  REQUIRE(x != nd::kNoSignal);
  REQUIRE(y != nd::kNoSignal);

  const nd::LogicNodeId first =
      f.impl.add_arithmetic(x, y, nd::kNoSignal, nd::ArithmeticOp::Add, 1);
  const nd::LogicNodeId second =
      f.impl.add_arithmetic(y, x, nd::kNoSignal, nd::ArithmeticOp::Add, 1);
  CHECK(f.impl.add_wire(first, second));
  CHECK(f.impl.add_wire(second, first));

  for (int i = 0; i < 100; ++i) {
    f.impl.update(nd::kLogicTickSeconds);
  }

  CHECK(f.impl.stats().ticks == 100);
  CHECK(f.impl.stats().cycle_nodes == 2);
  CHECK(f.impl.stats().last_evaluated == 2);

  CHECK(f.net.get_signal(nd::kNoSignal) == 0);
  CHECK(f.net.get_signal(static_cast<nd::SignalId>(60000)) == 0);
  f.net.set_signal(static_cast<nd::SignalId>(60000), 5);
  CHECK(f.net.get_signal(static_cast<nd::SignalId>(60000)) == 0);

  // Оба входа отсутствуют: arithmetic читает 0 и constant = 0.
  const nd::LogicNodeId empty =
      f.impl.add_arithmetic(missing, nd::kNoSignal, nd::kNoSignal, nd::ArithmeticOp::Add, 0);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(missing) == 0);
  CHECK(f.impl.node_value(empty) == 0);
}

TEST_CASE("logic: intern is idempotent", "[logic]") {
  nd::SignalNetwork::Impl impl;
  nd::SignalNetwork net(&impl);

  const nd::SignalId alpha1 = net.intern("alpha");
  const nd::SignalId alpha2 = net.intern("alpha");
  const nd::SignalId beta = net.intern("beta");
  REQUIRE(alpha1 != nd::kNoSignal);
  CHECK(alpha1 == alpha2);
  CHECK(beta != nd::kNoSignal);
  CHECK(beta != alpha1);
  CHECK(impl.signal_count() == 2);

  CHECK(net.intern("") == nd::kNoSignal);
  CHECK(impl.signal_id("alpha") == alpha1);
  CHECK(impl.signal_id("unknown") == nd::kNoSignal);
  CHECK(impl.signal_name(alpha1) == std::string_view("alpha"));
  CHECK(impl.signal_name(nd::kNoSignal).empty());

  CHECK(net.get_signal(alpha1) == 0);
  net.set_signal(alpha1, 42);
  CHECK(net.get_signal(alpha1) == 42);
  CHECK(net.get_signal(beta) == 0);
}

TEST_CASE("logic: default handle is inert", "[logic]") {
  nd::SignalNetwork empty;
  CHECK(empty.intern("x") == nd::kNoSignal);
  empty.set_signal(static_cast<nd::SignalId>(1), 5);
  CHECK(empty.get_signal(static_cast<nd::SignalId>(1)) == 0);
  empty.update(nd::kLogicTickSeconds);
}

TEST_CASE("logic: system ticks at 4 Hz and reports stats", "[logic]") {
  nd::LogicSystem system;

  const nd::SignalId x = system.network().intern("x");
  REQUIRE(x != nd::kNoSignal);
  system.impl().add_constant(x, 7);

  CHECK_FALSE(system.tick(0.125f));
  CHECK(system.steps() == 0);
  CHECK(system.tick(0.125f));
  CHECK(system.steps() == 1);
  CHECK(system.stats().ticks == 1);
  CHECK(system.stats().nodes == 1);
  CHECK(system.stats().combinators == 1);
  CHECK(system.stats().last_evaluated == 1);
  CHECK(system.network().get_signal(x) == 7);

  CHECK(system.tick(0.5f));
  CHECK(system.steps() == 3);
  CHECK(system.stats().ticks == 3);
}

TEST_CASE("logic: 1000 nodes meet the 4 Hz budget", "[logic]") {
  Fixture f;

  const nd::SignalId root = f.sig("root");
  REQUIRE(root != nd::kNoSignal);

  nd::LogicNodeId previous = f.impl.add_constant(root, 1);
  nd::SignalId previous_signal = root;

  for (int i = 0; i < 999; ++i) {
    char name[32];
    std::snprintf(name, sizeof(name), "s%d", i);
    const nd::SignalId out = f.net.intern(name);
    REQUIRE(out != nd::kNoSignal);
    const nd::LogicNodeId node =
        f.impl.add_arithmetic(out, previous_signal, nd::kNoSignal, nd::ArithmeticOp::Add, 1);
    CHECK(f.impl.add_wire(previous, node));
    previous = node;
    previous_signal = out;
  }

  CHECK(f.impl.stats().nodes == 1000);
  f.impl.rebuild_order();
  CHECK(f.impl.stats().cycle_nodes == 0);
  f.impl.update(nd::kLogicTickSeconds); // прогрев: порядок и буферы построены

  std::vector<double> samples;
  samples.reserve(200);
  for (int i = 0; i < 200; ++i) {
    const auto start = std::chrono::steady_clock::now();
    f.impl.update(nd::kLogicTickSeconds);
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

  std::printf("[logic] 1000 nodes: mean %.4f ms, p95 %.4f ms (budget %.1f ms)\n", mean, p95,
              kBudgetMs);
  CHECK(p95 < kBudgetMs);
}
