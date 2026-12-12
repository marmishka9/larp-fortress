// tests/industry/fluids/test_fluids.cpp — тесты M6-FLUIDS-01 (трубы, давление).
//
// Зона: tests/industry/fluids/** (AGENTS.md §2). Фреймворк выбирается так же,
// как в tests/CMakeLists.txt: Catch2 при наличии, иначе встроенный mini-раннер.
//
// Покрытие (acceptance задачи):
//   * бак -> труба -> бак: объём сохраняется на каждом тике, жидкость доходит;
//   * давление выравнивается, поток не превышает пропускную способность;
//   * закрытый клапан перекрывает поток, открытый — пропускает;
//   * разные FluidId через общее ребро не смешиваются;
//   * насос (pump boost) увеличивает поток относительно обычной трубы;
//   * перелив (overflow) и утечки (leak) учитываются в статистике;
//   * FluidSystem тикает ровно на 10 Гц и считает активные сети;
//   * 10k труб, 10 Гц — в пределах бюджета (Debug 10 мс, Release 4 мс).
//
// Собирать: cmake --build build/tasks/M6-FLUIDS-01 --target industry_fluids_tests
// Тест:     ctest --test-dir build/tasks/M6-FLUIDS-01 -R industry_fluids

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
  constexpr double kBudgetMs = 10.0; // Debug-запас (acceptance: Debug 10 мс)
#endif

  std::printf("industry_fluids: 10k pipes avg %.3f ms, p95 %.3f ms (budget %.1f ms)\n", avg_ms,
              p95_ms, kBudgetMs);

  REQUIRE(avg_ms < kBudgetMs);
  REQUIRE(p95_ms < kBudgetMs);
}
