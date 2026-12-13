// tests/industry/mining/test_mining.cpp — тесты задач M6-MINING-01,
// M6-MINING-02.
//
// Зона: tests/industry/mining/** (AGENTS.md §2).
//
// Покрытие (acceptance задач):
//   * буровая на руде даёт руду, жила истощается (material -> 0);
//   * нефтекачка даёт нефть, уровень пласта в тайле уменьшается и обнуляется;
//   * без питания машина в blocked и не добывает; выключение останавливает;
//   * 100 буровых × 100 тиков укладываются в бюджет (Debug 10 мс);
//   * за прогон нет ни потерь, ни дублей: выход + остаток == исходный запас;
//   * профиль жилы детерминирован, качество/богатство зависят от жилы;
//   * истощение и регенерация детерминированы и сохраняют баланс
//     (produced + remaining == initial + regenerated);
//   * побочные ресурсы выдаются отдельной очередью и не искажают основной
//     выход;
//   * две машины на одном тайле не вычерпывают запас дважды.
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
constexpr nd::DefId kStoneItem = 77;
constexpr nd::DefId kStoneMaterial = 88;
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

// Пассивная (power_draw_w == 0) буровая: тесты качества/регенерации не должны
// зависеть от флага питания.
mining::MiningSpec passive_drill_spec(std::uint8_t quality = 0) {
  mining::MiningSpec spec;
  spec.kind = mining::MiningKind::Drill;
  spec.ore_item = kOreItem;
  spec.coal_item = kCoalItem;
  spec.power_draw_w = 0.0f;
  spec.vein_tuning.quality_min = quality;
  spec.vein_tuning.quality_max = quality;
  return spec;
}

struct RegenSnapshot {
  std::uint64_t produced = 0;
  std::uint32_t remaining = 0;
  std::uint32_t regenerated = 0;
  float fraction = 0.0f;
  bool exhausted = false;
  std::uint16_t material = 0;
};

// Один и тот же детерминированный прогон: регенерация плюс добыча с выдачей.
// Инвариант проверяется на каждом тике, поэтому потери/дубли ловятся сразу.
RegenSnapshot run_regen_scenario(nd::World& world) {
  const nd::Vec3i pos = tile(2, 2, 0);
  world.at(pos).material = 7;

  mining::MiningSpec spec = passive_drill_spec();
  spec.vein_reserve = 4;
  spec.solid_rate_per_s = 10.0f;
  spec.regen_units_per_s = 2.0f;

  mining::MiningSystem system(world);
  const std::uint32_t index = system.add_machine(pos, spec);
  for (int tick = 0; tick < 240; ++tick) {
    system.tick();
    const mining::MiningState& state = system.machine(index)->state;
    REQUIRE(state.produced_items + state.remaining_units ==
            4u + static_cast<std::uint64_t>(state.regenerated_units));
    if (tick % 7 == 0) {
      nd::ItemStack out;
      while (system.take_item_output(index, out)) {
        // Выдача не меняет запас: проверяем, что она не теряет и не дублирует.
      }
    }
  }

  const mining::MiningState& state = system.machine(index)->state;
  RegenSnapshot snapshot;
  snapshot.produced = state.produced_items;
  snapshot.remaining = state.remaining_units;
  snapshot.regenerated = state.regenerated_units;
  snapshot.fraction = state.regen_fraction_units;
  snapshot.exhausted = state.exhausted;
  snapshot.material = world.at(pos).material;
  return snapshot;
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

TEST_CASE("industry_mining: vein profile is deterministic and bounded", "[industry_mining]") {
  mining::VeinTuning tuning;
  tuning.quality_min = 1;
  tuning.quality_max = 3;
  tuning.richness_min = 1.0f;
  tuning.richness_max = 2.0f;

  const mining::VeinProfile first = mining::vein_profile(tile(0, 0, 0), 7, 0, tuning);
  const mining::VeinProfile repeat = mining::vein_profile(tile(0, 0, 0), 7, 0, tuning);
  REQUIRE(first.quality == repeat.quality);
  REQUIRE(first.byproduct_quality == repeat.byproduct_quality);
  REQUIRE(near(first.richness, repeat.richness, 0.0f));

  bool varied = false;
  for (int i = 1; i < 64; ++i) {
    const nd::Vec3i pos = tile(i % 8, i / 8, 0);
    const mining::VeinProfile profile = mining::vein_profile(pos, 7, 0, tuning);
    REQUIRE(profile.quality >= 1u);
    REQUIRE(profile.quality <= 3u);
    REQUIRE(profile.byproduct_quality >= 1u);
    REQUIRE(profile.byproduct_quality <= 3u);
    REQUIRE(profile.richness >= 1.0f - 1e-6f);
    REQUIRE(profile.richness <= 2.0f + 1e-6f);
    if (profile.quality != first.quality || !near(profile.richness, first.richness, 0.0f)) {
      varied = true;
    }
  }
  REQUIRE(varied); // разные тайлы = разные жилы

  // Клампинг: качество выше kMaxQuality и инвертированный диапазон богатства.
  mining::VeinTuning clamped;
  clamped.quality_min = 9;
  clamped.quality_max = 9;
  clamped.richness_min = 3.0f;
  clamped.richness_max = 0.5f;
  const mining::VeinProfile profile = mining::vein_profile(tile(1, 1, 1), 7, 0, clamped);
  REQUIRE(profile.quality == mining::kMaxQuality);
  REQUIRE(profile.byproduct_quality == mining::kMaxQuality);
  REQUIRE(near(profile.richness, 3.0f, 1e-6f));
}

TEST_CASE("industry_mining: vein quality goes into the produced item", "[industry_mining]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const nd::Vec3i pos = tile(3, 1, 0);
  world.at(pos).material = 7;

  mining::MiningSpec spec = passive_drill_spec(2);
  spec.vein_reserve = 3;
  spec.solid_rate_per_s = 10.0f;

  mining::MiningSystem system(world);
  const std::uint32_t index = system.add_machine(pos, spec);
  REQUIRE(system.machine(index)->state.quality == 2);

  for (int i = 0; i < 20; ++i) {
    system.tick();
  }

  nd::ItemStack out;
  REQUIRE(system.take_item_output(index, out));
  REQUIRE(out.def == kOreItem);
  REQUIRE(out.count == 3);
  REQUIRE(out.quality == 2);
  REQUIRE_FALSE(system.take_item_output(index, out));
}

TEST_CASE("industry_mining: vein richness changes the yield", "[industry_mining]") {
  mining::VeinTuning tuning;
  tuning.richness_min = 0.5f;
  tuning.richness_max = 2.0f;

  mining::MiningSpec spec = passive_drill_spec();
  spec.vein_reserve = 100;
  spec.vein_tuning = tuning;

  nd::World world;
  make_world(world, 40, 4, 4);
  mining::MiningSystem system(world);

  std::uint32_t min_units = 0xFFFFFFFFu;
  std::uint32_t max_units = 0;
  for (int x = 0; x < 32; ++x) {
    const nd::Vec3i pos = tile(x, 0, 0);
    world.at(pos).material = 7;
    const std::uint32_t index = system.add_machine(pos, spec);

    const mining::VeinProfile profile = mining::vein_profile(pos, 7, 0, tuning);
    const std::uint32_t expected =
        static_cast<std::uint32_t>(std::lround(100.0 * static_cast<double>(profile.richness)));
    const mining::MiningState& state = system.machine(index)->state;
    REQUIRE(state.remaining_units == expected);
    REQUIRE(state.vein_capacity == expected);
    REQUIRE(state.remaining_units >= 50u);  // 100 * 0.5
    REQUIRE(state.remaining_units <= 200u); // 100 * 2.0
    min_units = std::min(min_units, state.remaining_units);
    max_units = std::max(max_units, state.remaining_units);
  }
  REQUIRE(min_units < max_units); // выход зависит от жилы
}

TEST_CASE("industry_mining: depletion and regeneration are deterministic", "[industry_mining]") {
  nd::World world_a;
  make_world(world_a, 8, 8, 4);
  const RegenSnapshot a = run_regen_scenario(world_a);

  nd::World world_b;
  make_world(world_b, 8, 8, 4);
  const RegenSnapshot b = run_regen_scenario(world_b);

  REQUIRE(a.produced > 0u);
  REQUIRE(a.regenerated > 0u);
  REQUIRE(a.produced == b.produced);
  REQUIRE(a.remaining == b.remaining);
  REQUIRE(a.regenerated == b.regenerated);
  REQUIRE(near(a.fraction, b.fraction, 0.0f));
  REQUIRE(a.exhausted == b.exhausted);
  REQUIRE(a.material == b.material);
}

TEST_CASE("industry_mining: regeneration restores a depleted vein", "[industry_mining]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const nd::Vec3i pos = tile(6, 5, 0);
  world.at(pos).material = 7;

  mining::MiningSpec spec = passive_drill_spec();
  spec.vein_reserve = 2;
  spec.solid_rate_per_s = 10.0f;
  spec.regen_units_per_s = 1.0f;

  mining::MiningSystem system(world);
  const std::uint32_t index = system.add_machine(pos, spec);
  for (int i = 0; i < 10; ++i) {
    system.tick();
  }
  REQUIRE(system.machine(index)->state.exhausted);
  REQUIRE(system.machine(index)->state.produced_items == 2u);
  REQUIRE(world.at(pos).material == 0);

  REQUIRE(system.set_enabled(index, false));
  for (int i = 0; i < 40; ++i) {
    system.tick();
  }

  const mining::MiningState& state = system.machine(index)->state;
  REQUIRE(state.regenerated_units == 2u);
  REQUIRE(state.remaining_units == 2u);
  REQUIRE_FALSE(state.exhausted);
  REQUIRE(world.at(pos).material == 7); // жила вернулась на карту
  REQUIRE(state.produced_items + state.remaining_units == 2u + state.regenerated_units);

  // После включения жила снова добывается, баланс сохраняется на каждом тике.
  REQUIRE(system.set_enabled(index, true));
  for (int i = 0; i < 40; ++i) {
    system.tick();
    const mining::MiningState& live = system.machine(index)->state;
    REQUIRE(live.produced_items + live.remaining_units == 2u + live.regenerated_units);
  }
  REQUIRE(system.machine(index)->state.produced_items > 2u);
}

TEST_CASE("industry_mining: fluid reservoir regenerates deterministically", "[industry_mining]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const nd::Vec3i pos = tile(1, 6, 0);
  world.at(pos).liquid = static_cast<std::uint8_t>(kWater);
  world.at(pos).liquid_level = 2; // 200 л

  mining::MiningSpec spec;
  spec.kind = mining::MiningKind::Pump;
  spec.fluid_rate_l_per_s = 100.0f;
  spec.power_draw_w = 0.0f;

  mining::MiningSystem system(world);
  const std::uint32_t index = system.add_machine(pos, spec);

  for (int i = 0; i < 40; ++i) {
    system.tick(); // 20 шагов по 10 л = 200 л
  }
  REQUIRE(system.machine(index)->state.exhausted);
  REQUIRE(world.at(pos).liquid == 0);
  REQUIRE(near(system.machine(index)->state.produced_litres, 200.0f, 1e-2f));

  // Регенерация включается после выработки, чтобы фаза была контролируемой.
  mining::MiningSystem::Machine* machine = system.machine(index);
  REQUIRE(machine != nullptr);
  machine->spec.regen_litres_per_s = 50.0f;
  REQUIRE(system.set_enabled(index, false));
  for (int i = 0; i < 20; ++i) {
    system.tick(); // 1 с = 50 л
  }

  const mining::MiningState& state = system.machine(index)->state;
  REQUIRE_FALSE(state.exhausted);
  REQUIRE(near(state.remaining_litres, 50.0f, 1e-2f));
  REQUIRE(near(state.regenerated_litres, 50.0f, 1e-2f));
  REQUIRE(world.at(pos).liquid == static_cast<std::uint8_t>(kWater));
  REQUIRE(world.at(pos).liquid_level == 1);
  REQUIRE(near(state.produced_litres + state.remaining_litres, 200.0f + state.regenerated_litres,
               1e-2f));

  REQUIRE(system.set_enabled(index, true));
  for (int i = 0; i < 40; ++i) {
    system.tick();
  }
  REQUIRE(system.machine(index)->state.produced_litres > 200.0f);
}

TEST_CASE("industry_mining: solid byproducts are separate and exact", "[industry_mining]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const nd::Vec3i pos = tile(5, 1, 0);
  world.at(pos).material = 7;

  mining::MiningSpec spec = passive_drill_spec(1);
  spec.vein_reserve = 9;
  spec.solid_rate_per_s = 10.0f;
  spec.byproduct_item = kStoneItem;
  spec.byproduct_material = kStoneMaterial;
  spec.byproduct_every_units = 2;

  mining::MiningSystem system(world);
  const std::uint32_t index = system.add_machine(pos, spec);
  for (int i = 0; i < 40; ++i) {
    system.tick();
  }

  const mining::MiningState& state = system.machine(index)->state;
  REQUIRE(state.produced_items == 9u);
  REQUIRE(state.pending_items == 9u);
  REQUIRE(state.produced_byproduct == 4u); // floor(9 / 2)
  REQUIRE(state.byproduct_carry_units == 1u);

  nd::ItemStack out;
  REQUIRE(system.take_item_output(index, out));
  REQUIRE(out.count == 9);
  REQUIRE(out.quality == 1);

  REQUIRE(system.take_byproduct_output(index, out));
  REQUIRE(out.def == kStoneItem);
  REQUIRE(out.material == kStoneMaterial);
  REQUIRE(out.quality == 1);
  REQUIRE(out.count == 4);
  REQUIRE_FALSE(system.take_byproduct_output(index, out));
  REQUIRE(state.pending_items == 0u); // побочный выход не съел основной
}

TEST_CASE("industry_mining: fluid byproducts are counted per litre", "[industry_mining]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const nd::Vec3i pos = tile(2, 6, 0);
  world.at(pos).liquid = static_cast<std::uint8_t>(kWater);
  world.at(pos).liquid_level = 1; // 100 л

  mining::MiningSpec spec;
  spec.kind = mining::MiningKind::Pump;
  spec.fluid_rate_l_per_s = 100.0f;
  spec.power_draw_w = 0.0f;
  spec.byproduct_item = kStoneItem;
  spec.byproduct_every_litres = 25;

  mining::MiningSystem system(world);
  const std::uint32_t index = system.add_machine(pos, spec);
  for (int i = 0; i < 20; ++i) {
    system.tick(); // 10 шагов по 10 л
  }

  const mining::MiningState& state = system.machine(index)->state;
  REQUIRE(state.exhausted);
  REQUIRE(near(state.produced_litres, 100.0f, 1e-2f));
  REQUIRE(state.produced_byproduct == 4u); // 100 / 25

  nd::ItemStack out;
  REQUIRE(system.take_byproduct_output(index, out));
  REQUIRE(out.def == kStoneItem);
  REQUIRE(out.count == 4);
  REQUIRE_FALSE(system.take_byproduct_output(index, out));
}

TEST_CASE("industry_mining: one machine per tile prevents double extraction", "[industry_mining]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const nd::Vec3i pos = tile(4, 3, 0);
  world.at(pos).material = 7;

  mining::MiningSpec spec = passive_drill_spec();
  spec.vein_reserve = 5;
  spec.solid_rate_per_s = 100.0f;

  mining::MiningSpec other = spec;
  other.vein_reserve = 50; // второй запас не должен появиться

  mining::MiningSystem system(world);
  const std::uint32_t first = system.add_machine(pos, spec);
  const std::uint32_t second = system.add_machine(pos, other);
  REQUIRE(second == first);
  REQUIRE(system.machine_count() == 1u);
  REQUIRE(system.machine(first)->state.remaining_units == 5u);
  REQUIRE(system.machine(first)->spec.vein_reserve == 5u);

  std::uint64_t collected = 0;
  for (int i = 0; i < 20; ++i) {
    system.tick();
    nd::ItemStack out;
    while (system.take_item_output(first, out)) {
      collected += out.count;
    }
  }
  REQUIRE(collected == 5u);
  REQUIRE(system.machine(first)->state.produced_items == 5u);
  REQUIRE(world.at(pos).material == 0);
}
