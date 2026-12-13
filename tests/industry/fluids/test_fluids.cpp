// tests/industry/fluids/test_fluids.cpp — тесты M6-FLUIDS-01/02
// (трубы, давление, насосы, клапаны, утечки, приоритеты).
//
// Зона: tests/industry/fluids/** (AGENTS.md §2). Фреймворк выбирается так же,
// как в tests/CMakeLists.txt: Catch2 при наличии, иначе встроенный mini-раннер.
//
// Покрытие M6-FLUIDS-01 (acceptance):
//   * бак -> труба -> бак: объём сохраняется на каждом тике, жидкость доходит;
//   * давление выравнивается, поток не превышает пропускную способность;
//   * закрытый клапан перекрывает поток, открытый — пропускает;
//   * разные FluidId через общее ребро не смешиваются;
//   * насос (pump boost) увеличивает поток относительно обычной трубы;
//   * перелив (overflow) и утечки (leak) учитываются в статистике;
//   * FluidSystem тикает ровно на 10 Гц и считает активные сети;
//   * 10k труб, 10 Гц — в пределах бюджета (acceptance M6-FLUIDS-02:
//     Debug < 5 мс; Release-запас 4 мс).
//
// Покрытие M6-FLUIDS-02:
//   * поток идёт по давлению, а не по порядку индексов узлов (обе стороны);
//   * напор насоса поднимает жидкость в бак с большим давлением;
//   * закрытый клапан держит нагнетание насоса, открытый — пропускает;
//   * масса сохраняется через сеть насос/клапан (включая purged_l/leaked_l);
//   * отрицательный объём и перелив клампятся, давление всегда в [0, 1];
//   * утечка узла (разрыв трубы) уменьшает объём и учитывается точно;
//     глобальная утечка не трогает баки;
//   * приоритет 1..5 задаёт порядок раздачи, значения зажимаются в [1, 5].
//
// Собирать: cmake --build build/tasks/M6-FLUIDS-02 --target industry_fluids_tests
// Тест:     ctest --test-dir build/tasks/M6-FLUIDS-02 -R fluids

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "fluids.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr nd::DefId kWater = 1;
constexpr nd::DefId kOil = 2;
constexpr float kEps = 1e-3f;

bool approx(float a, float b, float eps = kEps) {
  return std::fabs(a - b) <= eps;
}

nd::Vec3i tile(int x) {
  return nd::Vec3i{static_cast<std::int16_t>(x), 0, 0};
}

} // namespace

TEST_CASE("industry_fluids: tank -> pipe -> tank conserves volume", "[industry_fluids]") {
  nd::PipeNetwork::Impl impl;
  nd::PipeNetwork net(&impl);

  const nd::Vec3i tank_a = tile(0);
  const nd::Vec3i pipe = tile(1);
  const nd::Vec3i tank_b = tile(2);

  nd::fluids::add_tank(impl, tank_a, kWater, 1000.0f, 500.0f);
  net.add_pipe(pipe);
  nd::fluids::add_tank(impl, tank_b, kWater, 1000.0f, 0.0f);

  REQUIRE(nd::fluids::node_count(impl) == 3u);
  REQUIRE(nd::fluids::edge_count(impl) == 2u);

  const float initial = nd::fluids::total_volume(impl);
  REQUIRE(approx(initial, 500.0f));

  // Без потерь объём воды одинаков на каждом тике.
  for (int t = 0; t < 100; ++t) {
    net.update(0.1f);
    REQUIRE(approx(nd::fluids::total_volume(impl), initial));
  }

  // Жидкость реально дошла до второго бака и трубы, не смешавшись.
  REQUIRE(nd::fluids::volume_at(impl, tank_b) > 0.0f);
  REQUIRE(nd::fluids::fluid_at(impl, tank_b) == kWater);
  REQUIRE(nd::fluids::fluid_at(impl, pipe) == kWater);
}

TEST_CASE("industry_fluids: pressure equalizes and flow respects throughput", "[industry_fluids]") {
  nd::PipeNetwork::Impl impl;
  nd::PipeNetwork net(&impl);

  const nd::Vec3i p0 = tile(0);
  const nd::Vec3i p1 = tile(1);
  net.add_pipe(p0);
  net.add_pipe(p1);

  REQUIRE(approx(nd::fluids::inject(impl, p0, kWater, nd::kDefaultPipeCapacityL),
                 nd::kDefaultPipeCapacityL));
  REQUIRE(approx(nd::fluids::pressure_at(impl, p0), 1.0f));
  REQUIRE(approx(nd::fluids::pressure_at(impl, p1), 0.0f));

  net.update(0.1f);

  // Поток за тик не больше пропускной способности трубы, но и не ноль.
  const nd::FluidStats& s = nd::fluids::stats(impl);
  REQUIRE(s.max_edge_flow_l <= nd::kDefaultPipeThroughputL + 1e-3f);
  REQUIRE(s.max_edge_flow_l > 0.0f);

  for (int t = 0; t < 50; ++t) {
    net.update(0.1f);
  }

  // Давления (доли заполнения) выровнялись, объём сохранён.
  REQUIRE(approx(nd::fluids::pressure_at(impl, p0), nd::fluids::pressure_at(impl, p1)));
  REQUIRE(approx(nd::fluids::total_volume(impl), nd::kDefaultPipeCapacityL));
}

TEST_CASE("industry_fluids: closed valve blocks flow", "[industry_fluids]") {
  nd::PipeNetwork::Impl impl;
  nd::PipeNetwork net(&impl);

  const nd::Vec3i tank_a = tile(0);
  const nd::Vec3i pipe1 = tile(1);
  const nd::Vec3i valve = tile(2);
  const nd::Vec3i pipe2 = tile(3);
  const nd::Vec3i tank_b = tile(4);

  nd::fluids::add_tank(impl, tank_a, kWater, 1000.0f, 500.0f);
  net.add_pipe(pipe1);
  nd::fluids::add_valve(impl, valve, false);
  net.add_pipe(pipe2);
  nd::fluids::add_tank(impl, tank_b, kWater, 1000.0f, 0.0f);

  for (int t = 0; t < 20; ++t) {
    net.update(0.1f);
  }

  // Закрытый клапан не пускает воду за собой.
  REQUIRE(approx(nd::fluids::volume_at(impl, tank_b), 0.0f));
  REQUIRE(approx(nd::fluids::volume_at(impl, valve), 0.0f));
  REQUIRE(approx(nd::fluids::volume_at(impl, pipe2), 0.0f));

  // Открываем — поток пошёл.
  REQUIRE(nd::fluids::set_valve(impl, valve, true));
  for (int t = 0; t < 60; ++t) {
    net.update(0.1f);
  }
  REQUIRE(nd::fluids::volume_at(impl, tank_b) > 0.0f);
  REQUIRE(nd::fluids::fluid_at(impl, tank_b) == kWater);
}

TEST_CASE("industry_fluids: different fluids do not mix", "[industry_fluids]") {
  nd::PipeNetwork::Impl impl;
  nd::PipeNetwork net(&impl);

  const nd::Vec3i tank_a = tile(0);
  const nd::Vec3i pipe = tile(1);
  const nd::Vec3i tank_b = tile(2);

  nd::fluids::add_tank(impl, tank_a, kWater, 1000.0f, 500.0f);
  net.add_pipe(pipe);
  nd::fluids::add_tank(impl, tank_b, kOil, 1000.0f, 500.0f);

  for (int t = 0; t < 50; ++t) {
    net.update(0.1f);
  }

  // Вода заполнила трубу, но не попала в нефтяной бак; обе жидкости целы.
  REQUIRE(nd::fluids::fluid_at(impl, pipe) == kWater);
  REQUIRE(nd::fluids::fluid_at(impl, tank_b) == kOil);
  REQUIRE(approx(nd::fluids::volume_at(impl, tank_b), 500.0f));
  REQUIRE(approx(nd::fluids::total_volume(impl, kWater), 500.0f));
  REQUIRE(approx(nd::fluids::total_volume(impl, kOil), 500.0f));
}

TEST_CASE("industry_fluids: pump boost increases throughput", "[industry_fluids]") {
  const nd::Vec3i tank_big = tile(0);
  const nd::Vec3i middle = tile(1);

  nd::PipeNetwork::Impl plain;
  nd::PipeNetwork plain_net(&plain);
  nd::fluids::add_tank(plain, tank_big, kWater, 1000.0f, 1000.0f);
  nd::fluids::add_node(plain, middle, nd::FluidNodeKind::Pipe, 100.0f, 20.0f, 0.0f, true);
  plain_net.update(0.1f);
  const float plain_flow = nd::fluids::stats(plain).max_edge_flow_l;

  nd::PipeNetwork::Impl pumped;
  nd::PipeNetwork pumped_net(&pumped);
  nd::fluids::add_tank(pumped, tank_big, kWater, 1000.0f, 1000.0f);
  nd::fluids::add_node(pumped, middle, nd::FluidNodeKind::Pump, 100.0f, 20.0f, 1.0f, true);
  pumped_net.update(0.1f);
  const float pumped_flow = nd::fluids::stats(pumped).max_edge_flow_l;

  REQUIRE(approx(plain_flow, 20.0f));
  REQUIRE(approx(pumped_flow, 40.0f)); // (1 + boost) * throughput
  REQUIRE(pumped_flow > plain_flow);
}

TEST_CASE("industry_fluids: overflow and leak are accounted", "[industry_fluids]") {
  // Перелив: вливаем больше ёмкости бака.
  nd::PipeNetwork::Impl tank_impl;
  const nd::Vec3i tank = tile(0);
  nd::fluids::add_tank(tank_impl, tank, kWater, 100.0f, 0.0f);
  nd::fluids::inject(tank_impl, tank, kWater, 150.0f);
  REQUIRE(approx(nd::fluids::volume_at(tank_impl, tank), 100.0f));
  REQUIRE(nd::fluids::stats(tank_impl).overflow_events >= 1u);

  // Утечка: труба теряет долю объёма за тик.
  nd::PipeNetwork::Impl pipe_impl;
  const nd::Vec3i pipe = tile(0);
  nd::fluids::add_pipe(pipe_impl, pipe);
  nd::fluids::inject(pipe_impl, pipe, kWater, nd::kDefaultPipeCapacityL);
  nd::fluids::set_leak_rate(pipe_impl, 0.1f);
  const float before = nd::fluids::total_volume(pipe_impl);
  nd::fluids::solve(pipe_impl, 0.1f);
  REQUIRE(nd::fluids::total_volume(pipe_impl) < before);
  REQUIRE(nd::fluids::stats(pipe_impl).leaked_l > 0.0f);
}

TEST_CASE("industry_fluids: FluidSystem ticks at 10 Hz and counts active networks",
          "[industry_fluids]") {
  nd::FluidSystem system;
  system.add_tank(tile(0), kWater, 1000.0f, 500.0f);
  system.add_pipe(tile(1));
  system.add_tank(tile(2), kWater, 1000.0f, 0.0f);

  // 1.0 с = ровно 10 шагов по 0.1 с.
  system.update(1.0f);
  REQUIRE(system.steps() == 10u);
  REQUIRE(system.stats().ticks == 10u);

  // Одна связная сеть с водой считается активной.
  REQUIRE(system.active_networks() == 1u);

  // Контрактный handle видит то же состояние.
  nd::PipeNetwork net = system.network();
  net.add_pipe(nd::Vec3i{1, 1, 0});
  REQUIRE(nd::fluids::node_count(system.impl()) == 4u);
}

// --- M6-FLUIDS-02 ----------------------------------------------------------

TEST_CASE("industry_fluids: flow follows pressure, not node index order", "[industry_fluids]") {
  nd::PipeNetwork::Impl impl;
  nd::PipeNetwork net(&impl);

  const nd::Vec3i low = tile(0);  // индекс 0
  const nd::Vec3i high = tile(1); // индекс 1

  net.add_pipe(low);
  net.add_pipe(high);

  // Заполняем узел с БОЛЬШИМ индексом: решатель M6-FLUIDS-01 качал только по
  // возрастанию индексов и в этом случае не переносил бы ничего.
  REQUIRE(approx(nd::fluids::inject(impl, high, kWater, nd::kDefaultPipeCapacityL),
                 nd::kDefaultPipeCapacityL));
  net.update(0.1f);
  REQUIRE(nd::fluids::volume_at(impl, low) > 0.0f);

  for (int t = 0; t < 50; ++t) {
    net.update(0.1f);
  }
  REQUIRE(approx(nd::fluids::pressure_at(impl, low), nd::fluids::pressure_at(impl, high)));
  REQUIRE(approx(nd::fluids::total_volume(impl), nd::kDefaultPipeCapacityL, 1e-2f));
}

TEST_CASE("industry_fluids: pump head lifts fluid into a higher-pressure tank",
          "[industry_fluids]") {
  // Насос нагнетает в почти полный бак: без напора перепад давления мал,
  // с напором перекачивается заметный объём.
  const auto pumped_volume = [](float head) {
    nd::PipeNetwork::Impl impl;
    nd::PipeNetwork net(&impl);
    const nd::Vec3i tank = tile(0);
    const nd::Vec3i pump = tile(1);

    nd::fluids::add_tank(impl, tank, kWater, 1000.0f, 990.0f);
    nd::fluids::add_pump(impl, pump, 0.0f, head);
    // Насос питается через инжектор (вход от трубы/машины): насос с напором
    // не всосёт жидкость сам, если входное давление ниже напора.
    REQUIRE(approx(nd::fluids::inject(impl, pump, kWater, nd::kDefaultPipeCapacityL),
                   nd::kDefaultPipeCapacityL));

    for (int t = 0; t < 20; ++t) {
      net.update(0.1f);
    }
    return nd::fluids::volume_at(impl, tank) - 990.0f;
  };

  const float passive = pumped_volume(0.0f);
  const float lifted = pumped_volume(1.0f);
  REQUIRE(passive >= 0.0f);
  REQUIRE(lifted > passive + 1.0f);
}

TEST_CASE("industry_fluids: closed valve stops pump discharge", "[industry_fluids]") {
  nd::PipeNetwork::Impl impl;
  nd::PipeNetwork net(&impl);

  const nd::Vec3i pump = tile(0);
  const nd::Vec3i valve = tile(1);
  const nd::Vec3i tank = tile(2);

  nd::fluids::add_pump(impl, pump, 0.0f, 1.0f);
  nd::fluids::add_valve(impl, valve, false);
  nd::fluids::add_tank(impl, tank, kWater, 1000.0f, 500.0f);
  nd::fluids::inject(impl, pump, kWater, nd::kDefaultPipeCapacityL);

  for (int t = 0; t < 20; ++t) {
    net.update(0.1f);
  }

  // Клапан закрыт: нагнетание не проходит, насос держит свой объём.
  REQUIRE(approx(nd::fluids::volume_at(impl, tank), 500.0f));
  REQUIRE(approx(nd::fluids::volume_at(impl, valve), 0.0f));
  REQUIRE(approx(nd::fluids::volume_at(impl, pump), nd::kDefaultPipeCapacityL));

  REQUIRE(nd::fluids::set_valve(impl, valve, true));
  for (int t = 0; t < 40; ++t) {
    net.update(0.1f);
  }
  REQUIRE(nd::fluids::volume_at(impl, tank) > 500.0f);
  REQUIRE(nd::fluids::fluid_at(impl, tank) == kWater);
}

TEST_CASE("industry_fluids: mass is conserved through pump and valve network",
          "[industry_fluids]") {
  nd::PipeNetwork::Impl impl;
  nd::PipeNetwork net(&impl);

  const nd::Vec3i tank_a = tile(0);
  const nd::Vec3i pump = tile(1);
  const nd::Vec3i valve = tile(2);
  const nd::Vec3i tank_b = tile(3);

  nd::fluids::add_tank(impl, tank_a, kWater, 1000.0f, 500.0f);
  nd::fluids::add_pump(impl, pump, 1.0f, 0.0f);
  nd::fluids::add_valve(impl, valve, true);
  nd::fluids::add_tank(impl, tank_b, kWater, 1000.0f, 0.0f);

  const float initial = nd::fluids::total_volume(impl);
  REQUIRE(approx(initial, 500.0f));

  for (int t = 0; t < 200; ++t) {
    net.update(0.1f);
    // Масса = объём + утечка + срез клампом; ни один литр не появляется.
    const nd::FluidStats& s = nd::fluids::stats(impl);
    REQUIRE(approx(nd::fluids::total_volume(impl) + s.leaked_l + s.purged_l, initial, 5e-2f));
  }

  REQUIRE(nd::fluids::volume_at(impl, tank_b) > 0.0f);
  REQUIRE(approx(nd::fluids::total_volume(impl, kWater) + nd::fluids::stats(impl).purged_l, initial,
                 5e-2f));
  REQUIRE(approx(nd::fluids::stats(impl).leaked_l, 0.0f));
}

TEST_CASE("industry_fluids: negative volume is rejected, pressure stays in [0, 1]",
          "[industry_fluids]") {
  nd::PipeNetwork::Impl impl;
  const nd::Vec3i pipe = tile(0);
  nd::fluids::add_pipe(impl, pipe);

  // Отрицательная инъекция ничего не создаёт.
  REQUIRE(approx(nd::fluids::inject(impl, pipe, kWater, -5.0f), 0.0f));
  REQUIRE(approx(nd::fluids::volume_at(impl, pipe), 0.0f));
  REQUIRE(approx(nd::fluids::pressure_at(impl, pipe), 0.0f));

  // Перелив сверх ёмкости срезается и учитывается.
  REQUIRE(approx(nd::fluids::inject(impl, pipe, kWater, 15.0f), nd::kDefaultPipeCapacityL));
  REQUIRE(approx(nd::fluids::volume_at(impl, pipe), nd::kDefaultPipeCapacityL));
  REQUIRE(nd::fluids::stats(impl).overflow_events >= 1u);

  // Абсурдная утечка зажимается в kMaxLeakRate: объём не уходит в минус,
  // давление остаётся в [0, 1], масса сходится через leaked_l/purged_l.
  REQUIRE(nd::fluids::set_node_leak(impl, pipe, 5.0f));
  REQUIRE(approx(nd::fluids::node_leak_at(impl, pipe), nd::kMaxLeakRate));
  nd::fluids::solve(impl, 1.0f); // scale = 10

  const float pressure = nd::fluids::pressure_at(impl, pipe);
  REQUIRE(nd::fluids::volume_at(impl, pipe) >= 0.0f);
  REQUIRE(pressure >= 0.0f);
  REQUIRE(pressure <= 1.0f + 1e-6f);
  REQUIRE(nd::fluids::volume_at(impl, pipe) == 0.0f);

  const nd::FluidStats& s = nd::fluids::stats(impl);
  REQUIRE(approx(nd::fluids::total_volume(impl) + s.leaked_l + s.purged_l, 10.0f));
}

TEST_CASE("industry_fluids: node leak reduces volume, global leak spares tanks",
          "[industry_fluids]") {
  // Разрыв конкретной трубы: теряется ровно доля её объёма.
  nd::PipeNetwork::Impl burst;
  const nd::Vec3i pipe = tile(0);
  nd::fluids::add_pipe(burst, pipe);
  nd::fluids::inject(burst, pipe, kWater, nd::kDefaultPipeCapacityL);
  REQUIRE(nd::fluids::set_node_leak(burst, pipe, 0.25f));
  nd::fluids::solve(burst, 0.1f);

  REQUIRE(approx(nd::fluids::volume_at(burst, pipe), 7.5f));
  REQUIRE(approx(nd::fluids::stats(burst).leaked_l, 2.5f));
  REQUIRE(approx(nd::fluids::volume_at(burst, pipe) + nd::fluids::stats(burst).leaked_l,
                 nd::kDefaultPipeCapacityL));

  // Глобальная утечка действует на трубы, но не на баки.
  nd::PipeNetwork::Impl tank_impl;
  const nd::Vec3i tank = tile(10);
  nd::fluids::add_tank(tank_impl, tank, kWater, 100.0f, 100.0f);
  nd::fluids::set_leak_rate(tank_impl, 0.5f);
  nd::fluids::solve(tank_impl, 0.1f);
  REQUIRE(approx(nd::fluids::volume_at(tank_impl, tank), 100.0f));
  REQUIRE(approx(nd::fluids::stats(tank_impl).leaked_l, 0.0f));
}

TEST_CASE("industry_fluids: node priority orders who is served first", "[industry_fluids]") {
  nd::PipeNetwork::Impl impl;
  nd::PipeNetwork net(&impl);

  // Звезда: источник в (0,0,0), три ветки по разным осям, чтобы ветки были
  // соседями только источника (6-соседство не связывает их между собой).
  const nd::Vec3i source{0, 0, 0};
  const nd::Vec3i low{1, 0, 0};  // добавлен первым, приоритет 5
  const nd::Vec3i mid{0, 1, 0};  // приоритет 3
  const nd::Vec3i high{0, 0, 1}; // добавлен последним, приоритет 1

  nd::fluids::add_tank(impl, source, kWater, 1000.0f, 1000.0f);
  nd::fluids::add_node(impl, low, nd::FluidNodeKind::Pipe, nd::kDefaultPipeCapacityL,
                       nd::kDefaultPipeThroughputL, 0.0f, true, 0.0f, 5);
  nd::fluids::add_node(impl, mid, nd::FluidNodeKind::Pipe, nd::kDefaultPipeCapacityL,
                       nd::kDefaultPipeThroughputL, 0.0f, true, 0.0f, 3);
  nd::fluids::add_node(impl, high, nd::FluidNodeKind::Pipe, nd::kDefaultPipeCapacityL,
                       nd::kDefaultPipeThroughputL, 0.0f, true, 0.0f, 1);

  REQUIRE(nd::fluids::priority_at(impl, low) == static_cast<std::uint8_t>(5));
  REQUIRE(nd::fluids::priority_at(impl, mid) == static_cast<std::uint8_t>(3));
  REQUIRE(nd::fluids::priority_at(impl, high) == static_cast<std::uint8_t>(1));

  net.update(0.1f);

  // Источник отдаёт сначала высшему приоритету (1), хотя узел добавлен
  // последним; низший (5) получает остаток.
  REQUIRE(nd::fluids::volume_at(impl, high) > nd::fluids::volume_at(impl, mid));
  REQUIRE(nd::fluids::volume_at(impl, mid) > nd::fluids::volume_at(impl, low));

  // Приоритет зажимается в [1, 5].
  REQUIRE(nd::fluids::set_node_priority(impl, low, 0));
  REQUIRE(nd::fluids::priority_at(impl, low) == nd::kFluidPriorityMin);
  REQUIRE(nd::fluids::set_node_priority(impl, low, 9));
  REQUIRE(nd::fluids::priority_at(impl, low) == nd::kFluidPriorityMax);
  REQUIRE_FALSE(nd::fluids::set_node_priority(impl, tile(50), 1));
}

TEST_CASE("industry_fluids: pump settings are clamped and typed", "[industry_fluids]") {
  nd::PipeNetwork::Impl impl;
  const nd::Vec3i pump = tile(0);
  const nd::Vec3i pipe = tile(1);

  nd::fluids::add_pump(impl, pump, 1.0f, 0.5f);
  REQUIRE(approx(nd::fluids::pump_head_at(impl, pump), 0.5f));

  // Напор зажимается в [0, kMaxPumpHead], boost неотрицателен.
  REQUIRE(nd::fluids::set_pump(impl, pump, -2.0f, 99.0f));
  REQUIRE(approx(nd::fluids::pump_head_at(impl, pump), nd::kMaxPumpHead));
  const nd::FluidNode* pump_node = nd::fluids::find_node(impl, pump);
  REQUIRE(pump_node != nullptr);
  REQUIRE(approx(pump_node->pump_boost, 0.0f));

  nd::fluids::add_pipe(impl, pipe);
  // set_pump/set_valve на обычной трубе — false: тип узла не подменяется.
  REQUIRE_FALSE(nd::fluids::set_pump(impl, pipe, 1.0f, 1.0f));
  REQUIRE_FALSE(nd::fluids::set_valve(impl, pipe, false));
  REQUIRE_FALSE(nd::fluids::set_pump(impl, tile(50), 1.0f, 1.0f));
  REQUIRE_FALSE(nd::fluids::set_node_leak(impl, tile(50), 0.5f));
  REQUIRE(nd::fluids::pump_head_at(impl, tile(50)) == 0.0f);
  REQUIRE(nd::fluids::priority_at(impl, tile(50)) == nd::kFluidPriorityDefault);
}

TEST_CASE("industry_fluids: 10k pipes within the 10 Hz budget", "[industry_fluids]") {
  nd::PipeNetwork::Impl impl;
  nd::PipeNetwork net(&impl);

  constexpr int kPipeCount = 10000;
  for (int i = 0; i < kPipeCount; ++i) {
    net.add_pipe(tile(i));
  }
  REQUIRE(nd::fluids::node_count(impl) == static_cast<std::uint32_t>(kPipeCount));
  REQUIRE(nd::fluids::edge_count(impl) == static_cast<std::uint32_t>(kPipeCount - 1));

  // Немного жидкости, чтобы решатель не вырождался в «всё пусто».
  for (int i = 0; i < kPipeCount; i += 97) {
    nd::fluids::inject(impl, tile(i), kWater, 5.0f);
  }

  constexpr int kTicks = 120;
  std::vector<double> samples;
  samples.reserve(kTicks);
  for (int t = 0; t < kTicks; ++t) {
    const auto start = std::chrono::steady_clock::now();
    net.update(0.1f);
    const auto end = std::chrono::steady_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(end - start).count();
    samples.push_back(ms);
  }

  std::sort(samples.begin(), samples.end());
  double sum = 0.0;
  for (const double value : samples) {
    sum += value;
  }
  const double avg_ms = sum / static_cast<double>(samples.size());
  const double p95_ms = samples[static_cast<std::size_t>(samples.size() * 95 / 100)];

#if defined(NDEBUG)
  constexpr double kBudgetMs = 4.0;
#else
  constexpr double kBudgetMs = 5.0; // acceptance M6-FLUIDS-02: Debug < 5 мс
#endif

  std::printf("industry_fluids: 10k pipes avg %.3f ms, p95 %.3f ms (budget %.1f ms)\n", avg_ms,
              p95_ms, kBudgetMs);

  REQUIRE(avg_ms < kBudgetMs);
  REQUIRE(p95_ms < kBudgetMs);
}
