// tests/industry/mining/test_mining.cpp — тесты задачи M6-MINING-01.
//
// Зона: tests/industry/mining/** (AGENTS.md §2).
//
// Покрытие (acceptance задачи):
//   * буровая на руде даёт руду, жила истощается (material -> 0);
//   * нефтекачка даёт нефть, уровень пласта в тайле уменьшается и обнуляется;
//   * без питания машина в blocked и не добывает; выключение останавливает;
//   * 100 буровых × 100 тиков укладываются в бюджет (Debug 10 мс);
//   * за прогон нет ни потерь, ни дублей: выход + остаток == исходный запас.
//
// Бюджеты — docs/PERFORMANCE.md §2 (предметы/ленты/станки: 5 мс Release,
// 10 мс Debug на сцену).

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "mining.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace mining = nd::mining;

namespace {

using Clock = std::chrono::steady_clock;

constexpr nd::DefId kOreItem = 10;
constexpr nd::DefId kCoalItem = 11;
constexpr nd::DefId kOil = 40;
constexpr nd::DefId kWater = 41;
constexpr float kEps = 1e-3f;

nd::Vec3i tile(int x, int y = 0, int z = 0) {
  return nd::Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                   static_cast<std::int16_t>(z)};
}

void make_world(nd::World& world, int x, int y, int z) {
  world.size = tile(x, y, z);
  world.at(tile(0, 0, 0)).type = 1; // форсирует аллокацию
}

bool near(float a, float b, float eps = kEps) {
  return std::fabs(a - b) <= eps;
}

double millis(Clock::duration duration) {
  return std::chrono::duration<double, std::milli>(duration).count();
}

mining::MiningSpec drill_spec() {
  mining::MiningSpec spec;
  spec.kind = mining::MiningKind::Drill;
  spec.ore_item = kOreItem;
  spec.coal_item = kCoalItem;
  spec.vein_reserve = 5;
  spec.solid_rate_per_s = 10.0f;
  spec.power_draw_w = 100.0f;
  return spec;
}

mining::MiningSpec derrick_spec() {
  mining::MiningSpec spec;
  spec.kind = mining::MiningKind::OilDerrick;
  spec.oil_fluid = kOil;
  spec.fluid_rate_l_per_s = 1000.0f;
  spec.power_draw_w = 100.0f;
  return spec;
}

} // namespace

TEST_CASE("industry_mining: drill on ore yields ore and depletes the vein", "[industry_mining]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const nd::Vec3i pos = tile(2, 2, 0);
  world.at(pos).material = 7; // руда

  mining::MiningSystem system(world);
  const std::uint32_t index = system.add_machine(pos, drill_spec());
  REQUIRE(system.machine(index) != nullptr);
  REQUIRE(system.machine(index)->state.resource == mining::MiningResource::Ore);
  REQUIRE(system.machine(index)->state.remaining_units == 5u);
  REQUIRE_FALSE(system.machine(index)->state.exhausted);

  for (int i = 0; i < 20; ++i) {
    system.tick();
  }

  const mining::MiningState& state = system.machine(index)->state;
  REQUIRE(state.exhausted);
  REQUIRE(state.remaining_units == 0u);
  REQUIRE(state.produced_items == 5u);
  REQUIRE(world.at(pos).material == 0); // жила истощена и исчезла

  nd::ItemStack out;
  REQUIRE(system.take_item_output(index, out));
  REQUIRE(out.def == kOreItem);
  REQUIRE(out.count == 5);
  REQUIRE_FALSE(system.take_item_output(index, out)); // больше нечего
  REQUIRE(state.pending_items == 0u);
}

TEST_CASE("industry_mining: oil derrick pumps oil and drains the reservoir", "[industry_mining]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const nd::Vec3i pos = tile(3, 3, 0);
  world.at(pos).liquid = static_cast<std::uint8_t>(kOil);
  world.at(pos).liquid_level = 7; // 7 * 100 л = 700 л

  mining::MiningSystem system(world);
  const std::uint32_t index = system.add_machine(pos, derrick_spec());
  REQUIRE(system.machine(index)->state.resource == mining::MiningResource::Oil);
  REQUIRE(near(system.machine(index)->state.remaining_litres, 700.0f));

  // 4 базовых тика = 2 шага 10 Гц = 200 л; уровень 7 -> 5.
  for (int i = 0; i < 4; ++i) {
    system.tick();
  }
  REQUIRE(world.at(pos).liquid == static_cast<std::uint8_t>(kOil));
  REQUIRE(world.at(pos).liquid_level == 5);
  REQUIRE(near(system.machine(index)->state.produced_litres, 200.0f, 1e-2f));

  // До полного истощения: 700 л / 100 л за шаг = 7 шагов = 14 тиков.
  for (int i = 0; i < 20; ++i) {
    system.tick();
  }
  const mining::MiningState& state = system.machine(index)->state;
  REQUIRE(state.exhausted);
  REQUIRE(world.at(pos).liquid == 0);
  REQUIRE(world.at(pos).liquid_level == 0);
  REQUIRE(near(state.produced_litres, 700.0f, 1e-1f));

  float litres = 0.0f;
  nd::DefId fluid = 0;
  REQUIRE(system.take_fluid_output(index, litres, fluid));
  REQUIRE(fluid == kOil);
  REQUIRE(near(litres, 700.0f, 1e-1f));
  REQUIRE_FALSE(system.take_fluid_output(index, litres, fluid));
}

TEST_CASE("industry_mining: no power means blocked, restored power resumes", "[industry_mining]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const nd::Vec3i pos = tile(1, 1, 0);
  world.at(pos).material = 7;

  mining::MiningSystem system(world);
  const std::uint32_t index = system.add_machine(pos, drill_spec());
  REQUIRE(system.set_powered(index, false));

  for (int i = 0; i < 40; ++i) {
    system.tick();
  }
  REQUIRE(system.machine(index)->state.state == mining::kStateBlocked);
  REQUIRE(system.machine(index)->state.produced_items == 0u);
  REQUIRE(world.at(pos).material == 7); // тайл не тронут

  REQUIRE(system.set_powered(index, true));
  for (int i = 0; i < 20; ++i) {
    system.tick();
  }
  REQUIRE(system.machine(index)->state.produced_items > 0u);
  REQUIRE(system.stats().produced_items > 0u);
}

TEST_CASE("industry_mining: switching off stops extraction", "[industry_mining]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const nd::Vec3i pos = tile(4, 4, 0);
  world.at(pos).material = 7;

  mining::MiningSpec spec = drill_spec();
  spec.vein_reserve = 1000;
  spec.solid_rate_per_s = 1.0f;

  mining::MiningSystem system(world);
  const std::uint32_t index = system.add_machine(pos, spec);

  for (int i = 0; i < 20; ++i) {
    system.tick();
  }
  const std::uint64_t before = system.machine(index)->state.produced_items;
  REQUIRE(before == 1u);

  REQUIRE(system.set_enabled(index, false));
  for (int i = 0; i < 100; ++i) {
    system.tick();
  }
  REQUIRE(system.machine(index)->state.state == mining::kStateIdle);
  REQUIRE(system.machine(index)->state.produced_items == before);

  REQUIRE(system.set_enabled(index, true));
  for (int i = 0; i < 20; ++i) {
    system.tick();
  }
  REQUIRE(system.machine(index)->state.produced_items > before);
}

TEST_CASE("industry_mining: 100 drills for 100 ticks fit the tick budget", "[industry_mining]") {
  constexpr int kMachines = 100;
  constexpr int kTicks = 100;

  nd::World world;
  make_world(world, 16, 16, 4);

  mining::MiningSpec spec;
  spec.kind = mining::MiningKind::Drill;
  spec.ore_item = kOreItem;
  spec.vein_reserve = 1000000; // не истощается за прогон
  spec.solid_rate_per_s = 1.0f;
  spec.power_draw_w = 100.0f;
  spec.heat_w = 5.0f;
  spec.noise = 1.0f;

  mining::MiningSystem system(world);
  for (int i = 0; i < kMachines; ++i) {
    const nd::Vec3i pos = tile(i % 10, i / 10, 0);
    world.at(pos).material = 7;
    REQUIRE(system.add_machine(pos, spec) == static_cast<std::uint32_t>(i));
  }
  REQUIRE(system.machine_count() == static_cast<std::size_t>(kMachines));

  for (int i = 0; i < 5; ++i) {
    system.tick(); // прогрев
  }

  std::vector<double> samples;
  samples.reserve(kTicks);
  for (int i = 0; i < kTicks; ++i) {
    const Clock::time_point start = Clock::now();
    system.tick();
    samples.push_back(millis(Clock::now() - start));
  }

  std::sort(samples.begin(), samples.end());
  const std::size_t rank = (samples.size() * 95 + 99) / 100; // ceil(0.95 * n)
  const double p95_ms = samples[rank - 1];
  std::printf("industry_mining: 100 drills x %d ticks, p95 tick = %.4f ms\n", kTicks, p95_ms);

#if defined(NDEBUG)
  constexpr double kP95BudgetMs = 5.0;
#else
  constexpr double kP95BudgetMs = 10.0; // Debug: без оптимизаций
#endif
  REQUIRE(p95_ms < kP95BudgetMs);
  REQUIRE(system.stats().machines == static_cast<std::uint32_t>(kMachines));
  REQUIRE(system.stats().ticks == static_cast<std::uint64_t>(kTicks + 5));
}

TEST_CASE("industry_mining: solid extraction neither loses nor duplicates", "[industry_mining]") {
  constexpr std::uint32_t kReserve = 50;

  nd::World world;
  make_world(world, 8, 8, 4);
  const nd::Vec3i pos = tile(2, 1, 0);
  world.at(pos).material = 7;

  mining::MiningSpec spec;
  spec.kind = mining::MiningKind::Drill;
  spec.ore_item = kOreItem;
  spec.vein_reserve = kReserve;
  spec.solid_rate_per_s = 7.3f; // дробная скорость — проверяем накопление
  spec.power_draw_w = 100.0f;

  mining::MiningSystem system(world);
  const std::uint32_t index = system.add_machine(pos, spec);

  std::uint64_t collected = 0;
  for (int tick = 0; tick < 300; ++tick) {
    system.tick();
    if (tick % 3 == 0) {
      nd::ItemStack out;
      while (system.take_item_output(index, out)) {
        collected += out.count;
      }
    }
  }
  nd::ItemStack out;
  while (system.take_item_output(index, out)) {
    collected += out.count;
  }

  const mining::MiningState& state = system.machine(index)->state;
  REQUIRE(state.exhausted);
  REQUIRE(state.pending_items == 0u);
  REQUIRE(state.remaining_units == 0u);
  REQUIRE(collected + state.pending_items == state.produced_items);
  REQUIRE(state.produced_items + state.remaining_units == kReserve);
  REQUIRE(collected == kReserve); // ни потерь, ни дублей
}

TEST_CASE("industry_mining: fluid extraction neither loses nor duplicates", "[industry_mining]") {
  constexpr float kInitialLitres = 7.0f * mining::kLitresPerLevel; // 700 л

  nd::World world;
  make_world(world, 8, 8, 4);
  const nd::Vec3i pos = tile(5, 2, 0);
  world.at(pos).liquid = static_cast<std::uint8_t>(kWater);
  world.at(pos).liquid_level = 7;

  mining::MiningSpec spec;
  spec.kind = mining::MiningKind::Pump;
  spec.fluid_rate_l_per_s = 250.0f;
  spec.power_draw_w = 100.0f;

  mining::MiningSystem system(world);
  const std::uint32_t index = system.add_machine(pos, spec);
  REQUIRE(system.machine(index)->state.resource == mining::MiningResource::Water);

  float collected = 0.0f;
  for (int tick = 0; tick < 300; ++tick) {
    system.tick();
    if (tick % 5 == 0) {
      float litres = 0.0f;
      nd::DefId fluid = 0;
      while (system.take_fluid_output(index, litres, fluid)) {
        REQUIRE(fluid == kWater);
        collected += litres;
      }
    }
  }
  float litres = 0.0f;
  nd::DefId fluid = 0;
  while (system.take_fluid_output(index, litres, fluid)) {
    collected += litres;
  }

  const mining::MiningState& state = system.machine(index)->state;
  REQUIRE(state.exhausted);
  REQUIRE(state.pending_litres <= kEps);
  REQUIRE(state.remaining_litres <= kEps);
  REQUIRE(near(collected, kInitialLitres, 1e-1f));
  REQUIRE(near(state.produced_litres, kInitialLitres, 1e-1f));
  REQUIRE(world.at(pos).liquid == 0);
}
