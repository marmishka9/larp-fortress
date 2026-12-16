// tests/combat/hostile_ai/test_facility_ai_perf.cpp — нагрузка M9-HOSTILE-AI-01.
//
// 100 объектов по 4 устройства и 1 подтверждённой цели, 100 тиков каждый.
// Бюджет: < 4 мс в Release; конфигурация задачи Debug, поэтому проверяем
// < 10 мс. tick() не аллоцирует, поэтому запас большой.
//
// Дополнительно проверяется, что после 100 тиков объекты реально работают:
// состояние defense, турели стреляли, счётчики не переполнились.
//
// Зона: tests/combat/hostile_ai/** (AGENTS.md §2).

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "facility_ai.hpp"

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

nd::EntityId entity(int id) {
  return static_cast<nd::EntityId>(id);
}

constexpr std::size_t kFacilities = 100;
constexpr std::size_t kTicks = 100;

} // namespace

TEST_CASE("combat_hostile_ai: 100 facilities x 100 ticks under budget",
          "[combat_hostile_ai][perf]") {
  std::array<nd::FacilityAI, kFacilities> facilities{};

  for (nd::FacilityAI& ai : facilities) {
    nd::FacilityConfig config;
    config.alert_confirm_ticks = 1;
    config.calm_down_ticks = 100;
    config.turret_cooldown_ticks = 4;
    config.siren_pulse_ticks = 20;
    config.turret_range_tiles = 64.0f;
    ai.configure(config);
    ai.set_core(entity(1000), tile(0, 0, 0), 0.0f);

    REQUIRE(ai.add_device(nd::FacilityDeviceKind::Door, entity(1), tile(0, 0, 0)));
    REQUIRE(ai.add_device(nd::FacilityDeviceKind::Turret, entity(2), tile(0, 0, 0)));
    REQUIRE(ai.add_device(nd::FacilityDeviceKind::Drone, entity(3), tile(0, 0, 0)));
    REQUIRE(ai.add_device(nd::FacilityDeviceKind::Siren, entity(4), tile(0, 0, 0)));
    REQUIRE(
        ai.report_target(entity(100), tile(8, 0, 0), nd::FacilityTargetKind::Intruder, 1, true));
  }

  // Прогрев: первый тик переводит объекты в defense и запускает устройства.
  for (nd::FacilityAI& ai : facilities) {
    ai.tick();
  }

  const auto start = std::chrono::steady_clock::now();
  for (std::size_t tick = 0; tick < kTicks; ++tick) {
    for (nd::FacilityAI& ai : facilities) {
      ai.tick();
    }
  }
  const auto end = std::chrono::steady_clock::now();
  const double elapsed_ms = std::chrono::duration<double, std::milli>(end - start).count();

  std::printf("[combat_hostile_ai] %zu facilities x %zu ticks: %.3f ms\n", kFacilities, kTicks,
              elapsed_ms);

#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  CHECK(elapsed_ms < 40.0);
#else
  CHECK(elapsed_ms < 10.0);
#endif

  for (const nd::FacilityAI& ai : facilities) {
    CHECK(ai.state() == nd::FacilityState::Defense);
    CHECK(ai.tick_count() == kTicks + 1);
    const nd::FacilityDevice* turret = ai.find_device(entity(2));
    REQUIRE(turret != nullptr);
    CHECK(turret->actions > 0);
    CHECK(turret->actions <= kTicks + 1);
    CHECK(turret->target == entity(100));
  }
}

TEST_CASE("combat_hostile_ai: 100 tactical agents under 2 ms per tick",
          "[combat_hostile_ai][perf][tactics]") {
  // Тактическая нагрузка M7-HOSTILE-02: укрытия, две цели, фокус огня, турели,
  // дрон и двери на каждом из 100 объектов. Бюджет — 2 мс на тик для 100
  // агентов в Debug (задание M7-HOSTILE-02).
  std::array<nd::FacilityAI, kFacilities> facilities{};

  for (nd::FacilityAI& ai : facilities) {
    nd::FacilityConfig config;
    config.alert_confirm_ticks = 1;
    config.calm_down_ticks = 100;
    config.target_memory_ticks = 10'000; // цели живут всю сцену (200 тиков)
    config.turret_cooldown_ticks = 4;
    config.turret_range_tiles = 32.0f;
    config.focus_refresh_ticks = 5;
    config.cover_radius_tiles = 1.5f;
    config.retreat_loss_limit = 250; // сцену держим в бою, без отступления
    ai.configure(config);
    ai.set_core(entity(1000), tile(0, 0, 0), 0.0f);

    REQUIRE(ai.add_cover_point(tile(0, 0, 0), 0.5f));
    REQUIRE(ai.add_cover_point(tile(4, 0, 0), 0.3f));
    REQUIRE(ai.add_device(nd::FacilityDeviceKind::Door, entity(1), tile(0, 0, 0)));
    REQUIRE(ai.add_device(nd::FacilityDeviceKind::Turret, entity(2), tile(0, 0, 0)));
    REQUIRE(ai.add_device(nd::FacilityDeviceKind::Turret, entity(3), tile(4, 0, 0)));
    REQUIRE(ai.add_device(nd::FacilityDeviceKind::Drone, entity(4), tile(0, 0, 0)));
    REQUIRE(
        ai.report_target(entity(100), tile(8, 0, 0), nd::FacilityTargetKind::Intruder, 1, true));
    REQUIRE(ai.report_target(entity(101), tile(16, 0, 0), nd::FacilityTargetKind::Heavy, 4, true));
  }

  // Прогрев: первый тик входит в defense, привязывает укрытия и фокус.
  for (nd::FacilityAI& ai : facilities) {
    ai.tick();
  }

  constexpr std::size_t kTacticalTicks = 200;
  const auto start = std::chrono::steady_clock::now();
  for (std::size_t tick = 0; tick < kTacticalTicks; ++tick) {
    for (nd::FacilityAI& ai : facilities) {
      ai.tick();
    }
  }
  const auto end = std::chrono::steady_clock::now();
  const double elapsed_ms = std::chrono::duration<double, std::milli>(end - start).count();
  const double per_tick_ms = elapsed_ms / static_cast<double>(kTacticalTicks);

  std::printf("[combat_hostile_ai] %zu tactical agents x %zu ticks: %.3f ms/tick\n", kFacilities,
              kTacticalTicks, per_tick_ms);

  CHECK(per_tick_ms < 2.0);

  for (const nd::FacilityAI& ai : facilities) {
    CHECK(ai.state() == nd::FacilityState::Defense);
    CHECK(ai.focus_target() != nd::kNoEntity);
    const nd::FacilityDevice* turret = ai.find_device(entity(2));
    REQUIRE(turret != nullptr);
    CHECK(turret->cover_protection > 0.49f);
    CHECK(turret->cover != nd::kNoFacilityCover);
    CHECK(ai.incoming_hit_factor(entity(2)) < 0.98f);
  }
}
