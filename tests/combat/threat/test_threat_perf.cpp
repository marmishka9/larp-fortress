// tests/combat/threat/test_threat_perf.cpp — нагрузка, бюджет и утечки
// M7-THREAT-02.
//
// 500 тиков 1 Гц с коротким кулдауном: волны копятся до потолка 1000 юнитов,
// затем истекают, освобождают слоты и юниты. Тест проверяет, что:
//   * появляется >= 100 волн, одновременно живых — не больше ёмкости;
//   * живых юнитов никогда не больше kMaxLiveUnits;
//   * после истечения всех волн live_units() == 0 и слоты переиспользуются;
//   * resolve_wave() снимает волну и освобождает её юнитов.
// Бюджет по времени щедрый: горячий путь tick() не аллоцирует и не зависит от
// рендера, поэтому 500 тиков должны стоить доли миллисекунды.
//
// Зона: tests/combat/threat/** (AGENTS.md §2).

#include <chrono>
#include <cstdint>
#include <cstdio>

#include "threat.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::Vec3i tile(int x, int y = 0, int z = 0) {
  return nd::Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                   static_cast<std::int16_t>(z)};
}

void register_targets(nd::ThreatSystem& system) {
  system.add_target(nd::RaidTargetKind::Depot, tile(10, 10, 0));
  system.add_target(nd::RaidTargetKind::Depot, tile(-10, 10, 0));
  system.add_target(nd::RaidTargetKind::Residents, tile(0, 0, 0));
  system.add_target(nd::RaidTargetKind::Residents, tile(2, 2, 0));
  system.add_target(nd::RaidTargetKind::Turrets, tile(12, -12, 1));
  system.add_target(nd::RaidTargetKind::Turrets, tile(-12, -12, 1));
}

} // namespace

TEST_CASE("combat_threat: 100+ waves and 1000 units drain without leaks", "[combat_threat][perf]") {
  nd::ThreatSystem system;
  system.set_seed(31337);
  // Волна раз в секунду, жизнь длинная: волны копятся и упираются в потолок.
  system.configure(nd::ThreatConfig{1, 1, 200});
  system.set_bounds(tile(-60, -60, 0), tile(60, 60, 4));
  system.set_inputs(nd::ThreatInputs{60000.0f, 1000.0f, 100.0f, nd::ThreatRegion::Wasteland});
  register_targets(system);

  const auto start = std::chrono::steady_clock::now();
  std::uint32_t max_live = 0;
  std::size_t max_waves = 0;
  for (int i = 0; i < 500; ++i) {
    system.tick();
    if (system.live_units() > max_live) {
      max_live = system.live_units();
    }
    if (system.wave_count() > max_waves) {
      max_waves = system.wave_count();
    }
  }
  const auto end = std::chrono::steady_clock::now();
  const double elapsed_ms = std::chrono::duration<double, std::milli>(end - start).count();

  std::printf("[combat_threat] 500 ticks: %.3f ms, spawned=%u, max_live=%u, waves=%zu\n",
              elapsed_ms, system.spawned_total(), max_live, max_waves);

  CHECK(system.spawned_total() >= 100);
  CHECK(max_live <= nd::kMaxLiveUnits);
  CHECK(max_live == nd::kMaxLiveUnits); // потолок реально достигается и клампится
  CHECK(max_waves <= nd::kMaxThreatWaves);
  CHECK(elapsed_ms < 100.0);

  // Цели убраны: новых волн нет, все старые истекают и освобождают ресурсы.
  system.clear_targets();
  for (int i = 0; i < 400; ++i) {
    system.tick();
  }
  CHECK(system.wave_count() == 0);
  CHECK(system.live_units() == 0);

  // Слоты и юниты переиспользуются после дренажа.
  const std::uint32_t spawned_before = system.spawned_total();
  REQUIRE(system.add_target(nd::RaidTargetKind::Depot, tile(0, 0, 0)));
  system.tick();
  CHECK(system.spawned_total() == spawned_before + 1);
  REQUIRE(system.wave_count() == 1);

  const nd::ThreatWave* wave = nullptr;
  for (const nd::ThreatWave& candidate : system.waves()) {
    if (candidate.active) {
      wave = &candidate;
    }
  }
  REQUIRE(wave != nullptr);
  const std::uint32_t resolved_before = system.resolved_total();
  const nd::ThreatWaveId id = wave->id;
  REQUIRE(system.resolve_wave(id));
  CHECK(system.find_wave(id) == nullptr);
  CHECK(system.live_units() == 0);
  CHECK(system.resolved_total() == resolved_before + 1);
  CHECK_FALSE(system.resolve_wave(id));
}

TEST_CASE("combat_threat: 1000 raid calculations stay under 1 ms in Debug",
          "[combat_threat][perf]") {
  nd::ThreatSystem system;
  system.set_seed(424242);
  system.set_bounds(tile(-60, -60, 0), tile(60, 60, 4));
  system.set_inputs(nd::ThreatInputs{25000.0f, 400.0f, 60.0f, nd::ThreatRegion::Contested});
  register_targets(system);

  // 1000 расчётов масштаба: чистая арифметика без RNG и аллокаций.
  std::uint64_t tier_sum = 0;
  const auto tier_start = std::chrono::steady_clock::now();
  for (int i = 0; i < 1000; ++i) {
    const float wealth = static_cast<float>(i) * 17.0f;
    const float population = static_cast<float>(i);
    const float notoriety = static_cast<float>(i % 101);
    const auto region = static_cast<nd::ThreatRegion>(i % 4);
    const nd::ThreatInputs inputs{wealth, population, notoriety, region};
    tier_sum += nd::ThreatSystem::threat_tier(inputs);
  }
  const auto tier_end = std::chrono::steady_clock::now();
  const double tier_ms = std::chrono::duration<double, std::milli>(tier_end - tier_start).count();

  // 1000 полных планов рейда: RNG, выбор фракции/сценария/цели и состав.
  std::uint64_t plan_units = 0;
  const auto plan_start = std::chrono::steady_clock::now();
  for (int i = 0; i < 1000; ++i) {
    nd::RaidPlan plan{};
    if (system.plan_raid(plan)) {
      plan_units += plan.units;
    }
  }
  const auto plan_end = std::chrono::steady_clock::now();
  const double plan_ms = std::chrono::duration<double, std::milli>(plan_end - plan_start).count();

  std::printf("[combat_threat] 1000 tiers: %.3f ms, 1000 plans: %.3f ms\n", tier_ms, plan_ms);

  CHECK(tier_sum > 0);
  CHECK(plan_units > 0);
  CHECK(tier_ms < 1.0);
#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  CHECK(plan_ms < 5.0);
#else
  CHECK(plan_ms < 1.0);
#endif
}
