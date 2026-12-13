// tests/industry/logic/test_logic.cpp — тесты задач M6-LOGIC-01/02.
//
// Зона: tests/industry/logic/** (AGENTS.md §2).
//
// Что проверяем (docs/SPEC.md §10.6):
//   * цепочка constant+arithmetic -> decider -> actuator;
//   * селектор (first/last/max/min/sum/count);
//   * датчик бака управляет насосом, датчик времени и внешний источник;
//   * датчики предметов, энергии и жидкости (SensorKind::Item/Energy/Fluid);
//   * таймеры: повторяющийся, одноразовый, разрешение/сброс входом;
//   * счётчики: Up/Down/UpDown, шаг, насыщение, сброс;
//   * фронты: rising/falling/both, первый тик только запоминает вход;
//   * цикл сигналов не вешает сеть; отсутствующий сигнал читается как 0;
//   * intern идемпотентен, set/get/имя сигнала;
//   * LogicSystem: шаг 4 Гц с накоплением dt и статистика;
//   * 1000 узлов укладываются в бюджет 4 Гц (Release 2 мс, Debug 10 мс).

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <limits>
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

TEST_CASE("logic: item, energy and fluid sensors", "[logic]") {
  Fixture f;

  const auto read_value = [](void* context) -> std::int32_t {
    return *static_cast<std::int32_t*>(context);
  };

  const nd::SignalId item_signal = f.sig("item_count");
  const nd::SignalId energy_signal = f.sig("grid_charge");
  const nd::SignalId fluid_signal = f.sig("tank_volume");
  REQUIRE(item_signal != nd::kNoSignal);

  std::int32_t item = 12;
  std::int32_t energy = 340;
  std::int32_t fluid = 56;

  const nd::LogicNodeId item_sensor =
      f.impl.add_sensor(item_signal, nd::SensorKind::Item, nd::SensorSource{read_value, &item});
  const nd::LogicNodeId energy_sensor = f.impl.add_sensor(energy_signal, nd::SensorKind::Energy,
                                                          nd::SensorSource{read_value, &energy});
  const nd::LogicNodeId fluid_sensor =
      f.impl.add_sensor(fluid_signal, nd::SensorKind::Fluid, nd::SensorSource{read_value, &fluid});
  CHECK(item_sensor != nd::kInvalidLogicNode);
  CHECK(f.impl.stats().sensors == 3);

  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(item_signal) == 12);
  CHECK(f.net.get_signal(energy_signal) == 340);
  CHECK(f.net.get_signal(fluid_signal) == 56);

  item = 0;
  energy = 5;
  fluid = 999;
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(item_signal) == 0);
  CHECK(f.net.get_signal(energy_signal) == 5);
  CHECK(f.net.get_signal(fluid_signal) == 999);
  CHECK(energy_sensor != nd::kInvalidLogicNode);
  CHECK(fluid_sensor != nd::kInvalidLogicNode);

  // Без внешнего источника датчик предмета читается как 0.
  const nd::SignalId orphan_signal = f.sig("orphan_item");
  f.impl.add_sensor(orphan_signal, nd::SensorKind::Item);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(orphan_signal) == 0);
}

TEST_CASE("logic: timer repeat, one-shot and enable", "[logic]") {
  Fixture f;

  const nd::SignalId pulse = f.sig("pulse");
  const nd::LogicNodeId timer = f.impl.add_timer(pulse, 3, nd::TimerMode::Repeat);
  nd::LogicNode* timer_node = f.impl.node(timer);
  REQUIRE(timer_node != nullptr);
  CHECK(f.impl.stats().timers == 1);

  std::vector<std::int32_t> pulses;
  pulses.reserve(9);
  for (int i = 0; i < 9; ++i) {
    f.impl.update(nd::kLogicTickSeconds);
    pulses.push_back(timer_node->value);
  }
  const std::vector<std::int32_t> expected = {0, 0, 1, 0, 0, 1, 0, 0, 1};
  CHECK(pulses == expected);
  CHECK(f.net.get_signal(pulse) == 1); // последний тик серии — импульс
  CHECK(timer_node->timer_elapsed == 0);
  CHECK(f.impl.stats().last_evaluated == 1);

  // Вход разрешения: 0 удерживает таймер сброшенным, 1 запускает отсчёт.
  const nd::SignalId enable = f.sig("enable");
  const nd::SignalId gated = f.sig("gated");
  const nd::LogicNodeId gated_timer = f.impl.add_timer(gated, 2, nd::TimerMode::Repeat, enable);
  nd::LogicNode* gated_node = f.impl.node(gated_timer);
  REQUIRE(gated_node != nullptr);

  f.impl.update(nd::kLogicTickSeconds);
  CHECK(gated_node->value == 0);
  CHECK(gated_node->timer_elapsed == 0);

  f.net.set_signal(enable, 1);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(gated_node->value == 0);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(gated_node->value == 1);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(gated_node->value == 0);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(gated_node->value == 1);

  f.net.set_signal(enable, 0);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(gated_node->value == 0);
  CHECK(gated_node->timer_elapsed == 0);
  f.net.set_signal(enable, 1);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(gated_node->value == 0);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(gated_node->value == 1);

  // Одноразовый таймер стреляет один раз; reset_timer взводит его снова.
  const nd::SignalId once = f.sig("once");
  const nd::LogicNodeId one_shot = f.impl.add_timer(once, 2, nd::TimerMode::OneShot);
  nd::LogicNode* once_node = f.impl.node(one_shot);
  REQUIRE(once_node != nullptr);

  f.impl.update(nd::kLogicTickSeconds);
  CHECK(once_node->value == 0);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(once_node->value == 1);
  CHECK(once_node->timer_done);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(once_node->value == 0);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(once_node->value == 0);

  CHECK(f.impl.reset_timer(one_shot));
  CHECK_FALSE(once_node->timer_done);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(once_node->value == 0);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(once_node->value == 1);

  const nd::SignalId marker = f.sig("marker");
  CHECK_FALSE(f.impl.reset_timer(f.impl.add_constant(marker, 1)));
}

TEST_CASE("logic: counters accumulate deterministically", "[logic]") {
  Fixture f;

  const nd::SignalId inc = f.sig("inc");
  const nd::SignalId count = f.sig("count");
  const nd::LogicNodeId up = f.impl.add_counter(count, inc, nd::CounterMode::Up, 1);
  nd::LogicNode* up_node = f.impl.node(up);
  REQUIRE(up_node != nullptr);
  CHECK(f.impl.stats().counters == 1);

  f.net.set_signal(inc, 2);
  for (int i = 0; i < 3; ++i) {
    f.impl.update(nd::kLogicTickSeconds);
  }
  CHECK(f.net.get_signal(count) == 6);
  CHECK(up_node->counter_state == 6);
  CHECK(up_node->active);

  f.net.set_signal(inc, 0);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(count) == 6);

  // Насыщение int32 вместо переполнения.
  f.net.set_signal(inc, std::numeric_limits<std::int32_t>::max());
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(count) == std::numeric_limits<std::int32_t>::max());

  CHECK(f.impl.reset_counter(up));
  CHECK(up_node->counter_state == 0);
  CHECK_FALSE(up_node->active);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(count) == std::numeric_limits<std::int32_t>::max());

  // Без входа Down вычитает counter_step каждый тик.
  const nd::SignalId down_count = f.sig("down_count");
  const nd::LogicNodeId down =
      f.impl.add_counter(down_count, nd::kNoSignal, nd::CounterMode::Down, 2);
  CHECK(down != nd::kInvalidLogicNode);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(down_count) == -2);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(down_count) == -4);

  // UpDown: приращение минус второй вход.
  const nd::SignalId plus = f.sig("plus");
  const nd::SignalId minus = f.sig("minus");
  const nd::SignalId balance = f.sig("balance");
  f.net.set_signal(plus, 5);
  f.net.set_signal(minus, 2);
  const nd::LogicNodeId updown =
      f.impl.add_counter(balance, plus, nd::CounterMode::UpDown, 1, minus);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(balance) == 3);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(balance) == 6);
  CHECK(updown != nd::kInvalidLogicNode);
  const nd::SignalId counter_marker = f.sig("counter_marker");
  CHECK_FALSE(f.impl.reset_counter(f.impl.add_constant(counter_marker, 1)));
}

TEST_CASE("logic: edges detect transitions", "[logic]") {
  Fixture f;

  const nd::SignalId input = f.sig("edge_input");
  const nd::SignalId rising_out = f.sig("rising");
  const nd::SignalId falling_out = f.sig("falling");
  const nd::SignalId both_out = f.sig("both");

  const nd::LogicNodeId rising = f.impl.add_edge(rising_out, input, nd::EdgeKind::Rising);
  const nd::LogicNodeId falling = f.impl.add_edge(falling_out, input, nd::EdgeKind::Falling);
  const nd::LogicNodeId both = f.impl.add_edge(both_out, input, nd::EdgeKind::Both);
  CHECK(f.impl.stats().edges == 3);

  // Первый тик только запоминает вход: импульса нет.
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(rising_out) == 0);
  CHECK(f.net.get_signal(falling_out) == 0);
  CHECK(f.net.get_signal(both_out) == 0);

  f.net.set_signal(input, 1);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(rising_out) == 1);
  CHECK(f.net.get_signal(falling_out) == 0);
  CHECK(f.net.get_signal(both_out) == 1);

  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(rising_out) == 0);
  CHECK(f.net.get_signal(falling_out) == 0);
  CHECK(f.net.get_signal(both_out) == 0);

  f.net.set_signal(input, 0);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(rising_out) == 0);
  CHECK(f.net.get_signal(falling_out) == 1);
  CHECK(f.net.get_signal(both_out) == 1);

  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(falling_out) == 0);
  CHECK(f.net.get_signal(both_out) == 0);

  // Любое ненулевое значение считается «не ноль», не только 1.
  f.net.set_signal(input, 42);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(rising_out) == 1);
  f.impl.update(nd::kLogicTickSeconds);
  CHECK(f.net.get_signal(rising_out) == 0);

  CHECK(rising != nd::kInvalidLogicNode);
  CHECK(falling != nd::kInvalidLogicNode);
  CHECK(both != nd::kInvalidLogicNode);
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

TEST_CASE("logic: 1000 mixed timer/counter/edge nodes meet the budget", "[logic]") {
  Fixture f;

  nd::LogicNodeId previous = nd::kInvalidLogicNode;
  nd::SignalId previous_signal = nd::kNoSignal;

  for (int i = 0; i < 250; ++i) {
    char timer_name[32];
    char counter_name[32];
    char edge_name[32];
    char arith_name[32];
    std::snprintf(timer_name, sizeof(timer_name), "mt%d", i);
    std::snprintf(counter_name, sizeof(counter_name), "mc%d", i);
    std::snprintf(edge_name, sizeof(edge_name), "me%d", i);
    std::snprintf(arith_name, sizeof(arith_name), "ma%d", i);

    const nd::SignalId timer_signal = f.net.intern(timer_name);
    const nd::SignalId counter_signal = f.net.intern(counter_name);
    const nd::SignalId edge_signal = f.net.intern(edge_name);
    const nd::SignalId arith_signal = f.net.intern(arith_name);
    REQUIRE(timer_signal != nd::kNoSignal);
    REQUIRE(counter_signal != nd::kNoSignal);
    REQUIRE(edge_signal != nd::kNoSignal);
    REQUIRE(arith_signal != nd::kNoSignal);

    const nd::LogicNodeId timer =
        f.impl.add_timer(timer_signal, 3, nd::TimerMode::Repeat, previous_signal);
    if (previous != nd::kInvalidLogicNode) {
      CHECK(f.impl.add_wire(previous, timer));
    }

    const nd::LogicNodeId counter =
        f.impl.add_counter(counter_signal, timer_signal, nd::CounterMode::Up, 1);
    CHECK(f.impl.add_wire(timer, counter));

    const nd::LogicNodeId edge = f.impl.add_edge(edge_signal, counter_signal, nd::EdgeKind::Both);
    CHECK(f.impl.add_wire(counter, edge));

    const nd::LogicNodeId arith =
        f.impl.add_arithmetic(arith_signal, edge_signal, nd::kNoSignal, nd::ArithmeticOp::Add, 1);
    CHECK(f.impl.add_wire(edge, arith));

    previous = arith;
    previous_signal = arith_signal;
  }

  CHECK(f.impl.stats().nodes == 1000);
  CHECK(f.impl.stats().timers == 250);
  CHECK(f.impl.stats().counters == 250);
  CHECK(f.impl.stats().edges == 250);
  CHECK(f.impl.stats().combinators == 250);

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

  std::printf("[logic] 1000 mixed nodes: mean %.4f ms, p95 %.4f ms (budget %.1f ms)\n", mean, p95,
              kBudgetMs);
  CHECK(p95 < kBudgetMs);
}
