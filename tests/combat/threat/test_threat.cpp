// tests/combat/threat/test_threat.cpp — тесты задачи M7-THREAT-01.
//
// Зона: tests/combat/threat/** (AGENTS.md §2). Покрытие:
//   * волна создаётся на первом тике, цель берётся из зарегистрированных;
//   * спавн всегда у края и внутри границ участка;
//   * цели (склад/жители/турели) выбираются согласованно с типом цели волны;
//   * масштаб (юниты/уровень) растёт с богатством, известностью и регионом;
//   * кулдаун выдерживается и виден по next_wave_tick();
//   * детерминизм: один seed — одинаковые волны, разные seed — разные;
//   * без зарегистрированных целей волн нет.

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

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

bool same_tile(nd::Vec3i a, nd::Vec3i b) {
  return a.x == b.x && a.y == b.y && a.z == b.z;
}

bool inside(nd::Vec3i p, nd::Vec3i lo, nd::Vec3i hi) {
  return p.x >= lo.x && p.x <= hi.x && p.y >= lo.y && p.y <= hi.y && p.z >= lo.z && p.z <= hi.z;
}

bool on_edge(nd::Vec3i p, nd::Vec3i lo, nd::Vec3i hi) {
  return p.x == lo.x || p.x == hi.x || p.y == lo.y || p.y == hi.y;
}

// Волна на первом тике при готовом кулдауне и одной цели-складе.
nd::ThreatSystem make_basic_system() {
  nd::ThreatSystem system;
  system.set_seed(1234);
  system.set_bounds(tile(-40, -40, 0), tile(40, 40, 3));
  system.set_inputs(nd::ThreatInputs{2000.0f, 20.0f, nd::ThreatRegion::Frontier});
  system.add_target(nd::RaidTargetKind::Depot, tile(6, 3, 1));
  return system;
}

const nd::ThreatWave* first_active(const nd::ThreatSystem& system) {
  for (const nd::ThreatWave& wave : system.waves()) {
    if (wave.active) {
      return &wave;
    }
  }
  return nullptr;
}

// Прогон сценария с фиксированным seed: копит активные волны для сравнения.
void run_waves(std::uint64_t seed, std::uint32_t ticks, std::vector<nd::ThreatWave>& out) {
  nd::ThreatSystem system;
  system.set_seed(seed);
  system.set_bounds(tile(-25, -25, 0), tile(25, 25, 2));
  system.set_inputs(nd::ThreatInputs{4000.0f, 30.0f, nd::ThreatRegion::Contested});
  system.configure(nd::ThreatConfig{1, 1, 40});
  system.add_target(nd::RaidTargetKind::Depot, tile(4, 4, 0));
  system.add_target(nd::RaidTargetKind::Residents, tile(-4, 4, 0));
  system.add_target(nd::RaidTargetKind::Turrets, tile(4, -4, 0));
  for (std::uint32_t i = 0; i < ticks; ++i) {
    system.tick();
  }
  for (const nd::ThreatWave& wave : system.waves()) {
    if (wave.active) {
      out.push_back(wave);
    }
  }
}

// Отпечаток волны: все поля, которые определяет RNG и входы.
std::uint64_t wave_fingerprint(const nd::ThreatWave& wave) {
  std::uint64_t hash = static_cast<std::uint64_t>(wave.id);
  hash = hash * 131U + static_cast<std::uint64_t>(wave.faction);
  hash = hash * 131U + static_cast<std::uint64_t>(wave.style);
  hash = hash * 131U + static_cast<std::uint64_t>(wave.target_kind);
  hash = hash * 131U + static_cast<std::uint64_t>(wave.units);
  hash = hash * 131U + static_cast<std::uint64_t>(wave.spawn_tick);
  hash = hash * 131U + static_cast<std::uint64_t>(wave.arrive_tick);
  hash = hash * 131U + static_cast<std::uint64_t>(wave.expire_tick);
  hash = hash * 131U + static_cast<std::uint64_t>(static_cast<std::uint16_t>(wave.origin.x));
  hash = hash * 131U + static_cast<std::uint64_t>(static_cast<std::uint16_t>(wave.origin.y));
  hash = hash * 131U + static_cast<std::uint64_t>(static_cast<std::uint16_t>(wave.objective.x));
  return hash;
}

} // namespace

TEST_CASE("combat_threat: a wave is planned and spawned on the first tick", "[combat_threat]") {
  nd::ThreatSystem system = make_basic_system();
  REQUIRE(system.wave_count() == 0);

  system.tick();

  REQUIRE(system.spawned_total() == 1);
  REQUIRE(system.wave_count() == 1);

  const nd::ThreatWave* wave = first_active(system);
  REQUIRE(wave != nullptr);

  CHECK(wave->id != nd::kInvalidThreatWave);
  CHECK(static_cast<int>(wave->faction) < static_cast<int>(nd::ThreatFaction::Count));
  CHECK(static_cast<int>(wave->style) < static_cast<int>(nd::RaidStyle::Count));
  CHECK(static_cast<int>(wave->target_kind) < static_cast<int>(nd::RaidTargetKind::Count));
  // Цель одна, поэтому волна придёт именно на неё (fallback по типу цели).
  CHECK(same_tile(wave->objective, tile(6, 3, 1)));
  CHECK(wave->units >= 1);
  CHECK(wave->units <= nd::kMaxUnitsPerWave);
  CHECK(wave->spawn_tick == system.current_base_tick());
  CHECK(wave->arrive_tick > wave->spawn_tick);
  CHECK(wave->expire_tick > wave->arrive_tick);
  CHECK(system.live_units() == static_cast<std::uint32_t>(wave->units));
  CHECK(system.find_wave(wave->id) == wave);
}

TEST_CASE("combat_threat: waves spawn on the edge and stay in bounds", "[combat_threat]") {
  const nd::Vec3i lo = tile(-30, -20, 0);
  const nd::Vec3i hi = tile(30, 20, 2);

  nd::ThreatSystem system;
  system.set_seed(77);
  system.set_bounds(lo, hi);
  system.set_inputs(nd::ThreatInputs{5000.0f, 40.0f, nd::ThreatRegion::Contested});
  // Короткий кулдаун и жизнь: за прогон успевает появиться много волн.
  system.configure(nd::ThreatConfig{1, 1, 20});
  system.add_target(nd::RaidTargetKind::Depot, tile(4, 4, 0));
  system.add_target(nd::RaidTargetKind::Residents, tile(-8, 2, 1));
  system.add_target(nd::RaidTargetKind::Turrets, tile(12, -6, 0));

  for (int i = 0; i < 40; ++i) {
    system.tick();
  }

  REQUIRE(system.spawned_total() >= 40);
  REQUIRE(system.wave_count() > 0);

  for (const nd::ThreatWave& wave : system.waves()) {
    if (!wave.active) {
      continue;
    }
    CHECK(inside(wave.origin, lo, hi));
    CHECK(on_edge(wave.origin, lo, hi));
    CHECK(inside(wave.objective, lo, hi));
    CHECK(wave.origin.z >= lo.z);
    CHECK(wave.origin.z <= hi.z);
  }
}

TEST_CASE("combat_threat: raid targets come from the registered lists", "[combat_threat]") {
  const std::array<nd::Vec3i, 3> depots = {tile(5, 5, 0), tile(-5, 5, 0), tile(5, -5, 0)};
  const std::array<nd::Vec3i, 3> residents = {tile(0, 0, 0), tile(1, 0, 0), tile(2, 0, 0)};
  const std::array<nd::Vec3i, 3> turrets = {tile(9, 9, 1), tile(10, 9, 1), tile(9, 10, 1)};

  nd::ThreatSystem system;
  system.set_seed(2025);
  system.set_bounds(tile(-40, -40, 0), tile(40, 40, 3));
  system.set_inputs(nd::ThreatInputs{8000.0f, 55.0f, nd::ThreatRegion::Contested});
  system.configure(nd::ThreatConfig{1, 1, 60});

  for (const nd::Vec3i& pos : depots) {
    REQUIRE(system.add_target(nd::RaidTargetKind::Depot, pos));
  }
  for (const nd::Vec3i& pos : residents) {
    REQUIRE(system.add_target(nd::RaidTargetKind::Residents, pos));
  }
  for (const nd::Vec3i& pos : turrets) {
    REQUIRE(system.add_target(nd::RaidTargetKind::Turrets, pos));
  }
  REQUIRE(system.target_count() == 9U);

  int kinds_seen[static_cast<std::size_t>(nd::RaidTargetKind::Count)] = {0, 0, 0};
  for (int i = 0; i < 250; ++i) {
    system.tick();
  }
  REQUIRE(system.spawned_total() >= 100);

  for (const nd::ThreatWave& wave : system.waves()) {
    if (!wave.active) {
      continue;
    }
    ++kinds_seen[static_cast<std::size_t>(wave.target_kind)];

    bool matched = false;
    switch (wave.target_kind) {
    case nd::RaidTargetKind::Depot:
      for (const nd::Vec3i& pos : depots) {
        matched = matched || same_tile(wave.objective, pos);
      }
      break;
    case nd::RaidTargetKind::Residents:
      for (const nd::Vec3i& pos : residents) {
        matched = matched || same_tile(wave.objective, pos);
      }
      break;
    case nd::RaidTargetKind::Turrets:
      for (const nd::Vec3i& pos : turrets) {
        matched = matched || same_tile(wave.objective, pos);
      }
      break;
    case nd::RaidTargetKind::Count:
      break;
    }
    CHECK(matched);
  }

  int distinct = 0;
  for (int seen : kinds_seen) {
    if (seen > 0) {
      ++distinct;
    }
  }
  CHECK(distinct >= 2);
}

TEST_CASE("combat_threat: scale grows with wealth, notoriety and region", "[combat_threat]") {
  const nd::ThreatInputs poor{0.0f, 0.0f, nd::ThreatRegion::Safe};
  const nd::ThreatInputs rich{20000.0f, 100.0f, nd::ThreatRegion::Wasteland};

  CHECK(nd::ThreatSystem::threat_tier(poor) < nd::ThreatSystem::threat_tier(rich));

  const nd::ThreatInputs frontier_broke{0.0f, 0.0f, nd::ThreatRegion::Frontier};
  const nd::ThreatInputs frontier_rich{30000.0f, 0.0f, nd::ThreatRegion::Frontier};
  const std::uint16_t broke_tier = nd::ThreatSystem::threat_tier(frontier_broke);
  const std::uint16_t rich_tier = nd::ThreatSystem::threat_tier(frontier_rich);
  CHECK(broke_tier == 1);
  CHECK(rich_tier > broke_tier);

  // Тот же seed, тот же регион, та же цель: масштаб отличается только
  // богатством, поэтому сила волны строго больше.
  nd::ThreatSystem poor_system;
  poor_system.set_seed(4242);
  poor_system.set_bounds(tile(-20, -20, 0), tile(20, 20, 2));
  poor_system.set_inputs(frontier_broke);
  poor_system.add_target(nd::RaidTargetKind::Depot, tile(3, 3, 0));

  nd::ThreatSystem rich_system;
  rich_system.set_seed(4242);
  rich_system.set_bounds(tile(-20, -20, 0), tile(20, 20, 2));
  rich_system.set_inputs(frontier_rich);
  rich_system.add_target(nd::RaidTargetKind::Depot, tile(3, 3, 0));

  nd::RaidPlan poor_plan{};
  nd::RaidPlan rich_plan{};
  REQUIRE(poor_system.plan_raid(poor_plan));
  REQUIRE(rich_system.plan_raid(rich_plan));

  CHECK(poor_plan.tier < rich_plan.tier);
  CHECK(rich_plan.units > poor_plan.units);

  // Регион и известность тоже поднимают масштаб.
  nd::ThreatInputs quiet{1000.0f, 0.0f, nd::ThreatRegion::Frontier};
  nd::ThreatInputs infamous{1000.0f, 90.0f, nd::ThreatRegion::Wasteland};
  CHECK(nd::ThreatSystem::threat_tier(quiet) < nd::ThreatSystem::threat_tier(infamous));
}

TEST_CASE("combat_threat: cooldown delays the next wave", "[combat_threat]") {
  nd::ThreatSystem system = make_basic_system();

  system.tick();
  REQUIRE(system.spawned_total() == 1);

  const nd::Tick spawned_at = system.current_base_tick();
  const nd::Tick next = system.next_wave_tick();
  REQUIRE(next > spawned_at);

  // Кулдаун измеряется в секундах (1 Гц) и не выходит за пределы настроек.
  const nd::Tick gap_seconds =
      (next - spawned_at) / static_cast<nd::Tick>(nd::kThreatTicksPerSecond);
  CHECK(gap_seconds >= static_cast<nd::Tick>(nd::kMinRaidCooldownS));
  CHECK(gap_seconds <= static_cast<nd::Tick>(nd::kDefaultRaidCooldownS));

  // За секунду до открытия окна новой волны ещё нет.
  for (nd::Tick i = 0; i + 1 < gap_seconds; ++i) {
    system.tick();
  }
  CHECK(system.current_base_tick() + nd::kThreatTicksPerSecond == next);
  CHECK(system.spawned_total() == 1);

  system.tick();
  CHECK(system.spawned_total() == 2);
  CHECK(system.next_wave_tick() > next);
}

TEST_CASE("combat_threat: same seed repeats waves, different seed diverges", "[combat_threat]") {
  std::vector<nd::ThreatWave> a;
  std::vector<nd::ThreatWave> b;
  run_waves(9001, 20, a);
  run_waves(9001, 20, b);

  REQUIRE(!a.empty());
  REQUIRE(a.size() == b.size());
  for (std::size_t i = 0; i < a.size(); ++i) {
    CHECK(a[i].id == b[i].id);
    CHECK(a[i].faction == b[i].faction);
    CHECK(a[i].style == b[i].style);
    CHECK(a[i].target_kind == b[i].target_kind);
    CHECK(same_tile(a[i].origin, b[i].origin));
    CHECK(same_tile(a[i].objective, b[i].objective));
    CHECK(a[i].units == b[i].units);
    CHECK(a[i].spawn_tick == b[i].spawn_tick);
    CHECK(a[i].arrive_tick == b[i].arrive_tick);
    CHECK(a[i].expire_tick == b[i].expire_tick);
    CHECK(wave_fingerprint(a[i]) == wave_fingerprint(b[i]));
  }

  std::vector<nd::ThreatWave> c;
  run_waves(9002, 20, c);
  REQUIRE(!c.empty());
  REQUIRE(c.size() == a.size());

  bool diverged = false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (wave_fingerprint(a[i]) != wave_fingerprint(c[i])) {
      diverged = true;
    }
  }
  CHECK(diverged);
}

TEST_CASE("combat_threat: no targets means no waves", "[combat_threat]") {
  nd::ThreatSystem system;
  system.set_seed(5);
  system.set_bounds(tile(-10, -10, 0), tile(10, 10, 1));
  system.set_inputs(nd::ThreatInputs{1000.0f, 50.0f, nd::ThreatRegion::Wasteland});

  for (int i = 0; i < 10; ++i) {
    system.tick();
  }

  CHECK(system.wave_count() == 0);
  CHECK(system.spawned_total() == 0);
  CHECK(system.live_units() == 0);
  CHECK(nd::ThreatSystem::threat_tier(system.inputs()) > 0);
}
