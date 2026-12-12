// tests/combat/hostile_ai/test_facility_ai.cpp — тесты задачи
// M9-HOSTILE-AI-01.
//
// Зона: tests/combat/hostile_ai/** (AGENTS.md §2). Покрытие:
//   * вторжение -> alert -> defense; на тревоге двери запираются, турель
//     включается, но огонь открывает только в defense;
//   * потеря питания и потеря узла отключают объект: устройства гаснут,
//     двери разблокируются, lockdown снимается; после восстановления объект
//     возвращается в актуальное состояние;
//   * приоритеты целей: взломщик > тяжёлый > дрон > нарушитель, затем
//     уровень угрозы и расстояние;
//   * кулдауны турели: выстрел не чаще, чем раз в turret_cooldown_ticks;
//   * ёмкости фиксированы, слоты переиспользуются, у FacilityAI нет
//     собственной динамической памяти (статическая проверка).

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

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

const nd::FacilityDevice* device(const nd::FacilityAI& ai, nd::EntityId id) {
  return ai.find_device(id);
}

} // namespace

TEST_CASE("combat_hostile_ai: intrusion raises alert, doors lock, defense fires",
          "[combat_hostile_ai][state]") {
  nd::FacilityAI ai;
  nd::FacilityConfig config;
  config.alert_confirm_ticks = 3;
  config.calm_down_ticks = 5;
  config.turret_cooldown_ticks = 2;
  ai.configure(config);

  const nd::EntityId door_id = entity(1);
  const nd::EntityId turret_id = entity(2);
  const nd::EntityId siren_id = entity(3);
  const nd::EntityId intruder = entity(100);

  REQUIRE(ai.add_device(nd::FacilityDeviceKind::Door, door_id, tile(0, 0, 0)));
  REQUIRE(ai.add_device(nd::FacilityDeviceKind::Turret, turret_id, tile(0, 0, 0)));
  REQUIRE(ai.add_device(nd::FacilityDeviceKind::Siren, siren_id, tile(0, 0, 0)));
  ai.set_core(entity(50), tile(0, 0, 0), 0.0f);

  ai.tick();
  REQUIRE(ai.state() == nd::FacilityState::Idle);
  CHECK_FALSE(device(ai, door_id)->locked);
  CHECK_FALSE(device(ai, turret_id)->active);

  REQUIRE(ai.report_motion(tile(5, 0, 0), intruder));
  ai.tick();
  REQUIRE(ai.state() == nd::FacilityState::Alert);
  CHECK(device(ai, door_id)->locked);
  CHECK(device(ai, turret_id)->active);
  CHECK(device(ai, turret_id)->target == intruder);
  CHECK(device(ai, turret_id)->actions == 0); // на тревоге огня нет
  CHECK(device(ai, siren_id)->active);

  bool reached_defense = false;
  for (int i = 0; i < 10 && !reached_defense; ++i) {
    ai.tick();
    reached_defense = ai.state() == nd::FacilityState::Defense;
  }
  REQUIRE(reached_defense);
  CHECK(device(ai, turret_id)->actions >= 1);
  CHECK(device(ai, turret_id)->target == intruder);
  CHECK(device(ai, door_id)->locked);
}

TEST_CASE("combat_hostile_ai: power or node loss disables and lifts lockdown",
          "[combat_hostile_ai][power]") {
  nd::FacilityAI ai;
  ai.configure(nd::FacilityConfig{});

  const nd::EntityId core = entity(50);
  const nd::EntityId door_id = entity(1);
  const nd::EntityId turret_id = entity(2);
  const nd::EntityId drone_id = entity(3);
  const nd::EntityId siren_id = entity(4);
  const nd::EntityId turret_node = entity(70);
  const nd::EntityId hacker = entity(100);

  ai.set_core(core, tile(0, 0, 0), 50.0f);
  REQUIRE(ai.add_device(nd::FacilityDeviceKind::Door, door_id, tile(0, 0, 0)));
  REQUIRE(ai.add_device(nd::FacilityDeviceKind::Turret, turret_id, tile(0, 0, 0), turret_node));
  REQUIRE(ai.add_device(nd::FacilityDeviceKind::Drone, drone_id, tile(0, 0, 0)));
  REQUIRE(ai.add_device(nd::FacilityDeviceKind::Siren, siren_id, tile(0, 0, 0)));

  REQUIRE(ai.report_hack(hacker, tile(3, 0, 0)));
  ai.tick();
  REQUIRE(ai.state() == nd::FacilityState::Lockdown);
  REQUIRE(device(ai, door_id)->locked);
  REQUIRE(device(ai, turret_id)->active);
  REQUIRE(device(ai, drone_id)->active);
  REQUIRE(device(ai, siren_id)->active);

  const std::uint32_t turret_actions = device(ai, turret_id)->actions;
  const std::uint32_t drone_actions = device(ai, drone_id)->actions;

  // Потеря питания: объект отключён, lockdown снят, двери разблокированы.
  ai.set_power(false);
  ai.tick();
  CHECK(ai.disabled());
  CHECK_FALSE(ai.powered());
  CHECK(ai.state() == nd::FacilityState::Idle);
  CHECK_FALSE(device(ai, door_id)->locked);
  CHECK_FALSE(device(ai, turret_id)->active);
  CHECK_FALSE(device(ai, turret_id)->powered);
  CHECK_FALSE(device(ai, drone_id)->active);
  CHECK_FALSE(device(ai, siren_id)->active);
  CHECK(device(ai, turret_id)->actions == turret_actions);
  CHECK(device(ai, drone_id)->actions == drone_actions);

  // Питание вернулось: подтверждённый взлом снова переводит в lockdown.
  ai.set_power(true);
  ai.tick();
  CHECK_FALSE(ai.disabled());
  CHECK(ai.powered());
  CHECK(ai.state() == nd::FacilityState::Lockdown);
  CHECK(device(ai, door_id)->locked);

  // Потеря узла ядра отключает весь объект.
  REQUIRE(ai.set_node_online(core, false));
  ai.tick();
  CHECK(ai.disabled());
  CHECK(ai.state() == nd::FacilityState::Idle);
  CHECK_FALSE(device(ai, door_id)->locked);
  REQUIRE(ai.set_node_online(core, true));
  ai.tick();
  CHECK_FALSE(ai.disabled());
  CHECK(ai.state() == nd::FacilityState::Lockdown);

  // Потеря узла устройства отключает только его, объект остаётся в строю.
  REQUIRE(ai.set_node_online(turret_node, false));
  ai.tick();
  CHECK(ai.powered());
  CHECK_FALSE(device(ai, turret_id)->powered);
  CHECK_FALSE(device(ai, turret_id)->active);
  CHECK(device(ai, door_id)->powered);
  CHECK(device(ai, siren_id)->powered);
  REQUIRE(ai.set_node_online(turret_node, true));
  ai.tick();
  CHECK(device(ai, turret_id)->powered);

  // Контрактный PowerGrid: обесточенная сеть (нулевая доступная мощность)
  // отключает ядро; после detach объект снова на ручном питании.
  nd::FacilityAI grid_ai;
  grid_ai.set_core(entity(60), tile(0, 0, 0), 10.0f);
  grid_ai.attach_power(nd::PowerGrid{});
  grid_ai.tick();
  CHECK(grid_ai.disabled());
  CHECK(grid_ai.state() == nd::FacilityState::Idle);
  grid_ai.detach_power();
  grid_ai.tick();
  CHECK_FALSE(grid_ai.disabled());
  CHECK(grid_ai.powered());
}

TEST_CASE("combat_hostile_ai: target priorities and turret cooldowns",
          "[combat_hostile_ai][targeting]") {
  const nd::Vec3i origin = tile(0, 0, 0);
  const nd::EntityId intruder = entity(10);
  const nd::EntityId heavy = entity(11);
  const nd::EntityId hacker = entity(12);

  nd::FacilityAI ai;
  nd::FacilityConfig config;
  config.turret_range_tiles = 64.0f;
  config.turret_cooldown_ticks = 4;
  ai.configure(config);

  const nd::EntityId turret_id = entity(1);
  REQUIRE(ai.add_device(nd::FacilityDeviceKind::Turret, turret_id, tile(0, 0, 0)));
  ai.set_core(entity(50), origin, 0.0f);

  REQUIRE(ai.report_target(intruder, tile(1, 0, 0), nd::FacilityTargetKind::Intruder, 1, true));
  REQUIRE(ai.report_target(heavy, tile(20, 0, 0), nd::FacilityTargetKind::Heavy, 1, true));
  REQUIRE(ai.report_target(hacker, tile(40, 0, 0), nd::FacilityTargetKind::Hacker, 1, true));

  const nd::FacilityTarget* best = ai.best_target();
  REQUIRE(best != nullptr);
  CHECK(best->entity == hacker); // вид важнее расстояния

  const nd::FacilityTarget* hacker_target = nullptr;
  const nd::FacilityTarget* heavy_target = nullptr;
  for (std::size_t i = 0; i < ai.target_count(); ++i) {
    const nd::FacilityTarget* target = ai.target_at(i);
    REQUIRE(target != nullptr);
    if (target->entity == hacker) {
      hacker_target = target;
    } else if (target->entity == heavy) {
      heavy_target = target;
    }
  }
  REQUIRE(hacker_target != nullptr);
  REQUIRE(heavy_target != nullptr);
  CHECK(nd::FacilityAI::target_priority(*hacker_target, origin) >
        nd::FacilityAI::target_priority(*heavy_target, origin));

  // Турель в defense/lockdown стреляет в лучшую цель.
  ai.tick();
  REQUIRE(ai.state() == nd::FacilityState::Lockdown);
  CHECK(device(ai, turret_id)->target == hacker);
  CHECK(device(ai, turret_id)->actions == 1);

  // Кулдаун: 4 тика; после выстрела три тика тишины, на четвёртом — новый.
  ai.tick();
  ai.tick();
  ai.tick();
  CHECK(device(ai, turret_id)->actions == 1);
  ai.tick();
  CHECK(device(ai, turret_id)->actions == 2);

  // Одинаковый вид: ближайшая цель приоритетнее.
  nd::FacilityAI nearest;
  nearest.configure(config);
  nearest.set_core(entity(50), origin, 0.0f);
  REQUIRE(
      nearest.report_target(entity(20), tile(10, 0, 0), nd::FacilityTargetKind::Intruder, 1, true));
  REQUIRE(
      nearest.report_target(entity(21), tile(2, 0, 0), nd::FacilityTargetKind::Intruder, 1, true));
  const nd::FacilityTarget* nearest_best = nearest.best_target();
  REQUIRE(nearest_best != nullptr);
  CHECK(nearest_best->entity == entity(21));

  // Одинаковое расстояние: выше уровень угрозы — выше приоритет.
  nd::FacilityAI threat_ai;
  threat_ai.configure(config);
  threat_ai.set_core(entity(50), origin, 0.0f);
  REQUIRE(threat_ai.report_target(entity(30), tile(5, 0, 0), nd::FacilityTargetKind::Intruder, 1,
                                  true));
  REQUIRE(threat_ai.report_target(entity(31), tile(5, 0, 0), nd::FacilityTargetKind::Intruder, 9,
                                  true));
  const nd::FacilityTarget* threat_best = threat_ai.best_target();
  REQUIRE(threat_best != nullptr);
  CHECK(threat_best->entity == entity(31));

  // Цель вне дальности турели не вызывает выстрелов.
  nd::FacilityAI out_of_range;
  nd::FacilityConfig short_range;
  short_range.turret_range_tiles = 2.0f;
  out_of_range.configure(short_range);
  out_of_range.set_core(entity(50), origin, 0.0f);
  const nd::EntityId far_turret = entity(2);
  REQUIRE(out_of_range.add_device(nd::FacilityDeviceKind::Turret, far_turret, tile(0, 0, 0)));
  REQUIRE(out_of_range.report_target(entity(40), tile(10, 0, 0), nd::FacilityTargetKind::Intruder,
                                     1, true));
  out_of_range.tick();
  CHECK(out_of_range.state() == nd::FacilityState::Defense);
  CHECK(device(out_of_range, far_turret)->actions == 0);
  CHECK(device(out_of_range, far_turret)->target == nd::kNoEntity);
}

TEST_CASE("combat_hostile_ai: capacity is bounded and reused without heap ownership",
          "[combat_hostile_ai][leaks]") {
  static_assert(std::is_trivially_destructible_v<nd::FacilityAI>,
                "FacilityAI must own no heap state");
  static_assert(std::is_trivially_copyable_v<nd::FacilityAI>,
                "FacilityAI is a value; borrowed handles stay borrowed");

  nd::FacilityAI ai;

  for (int cycle = 0; cycle < 256; ++cycle) {
    for (std::size_t i = 0; i < nd::kMaxFacilityDevices; ++i) {
      REQUIRE(ai.add_device(nd::FacilityDeviceKind::Door, entity(static_cast<int>(i) + 1),
                            tile(static_cast<int>(i), 0, 0)));
    }
    CHECK(ai.device_count() == nd::kMaxFacilityDevices);
    CHECK_FALSE(ai.add_device(nd::FacilityDeviceKind::Door, entity(999), tile(0, 0, 0)));

    for (std::size_t i = 0; i < nd::kMaxFacilityTargets; ++i) {
      REQUIRE(ai.report_target(entity(static_cast<int>(i) + 1000), tile(static_cast<int>(i), 0, 0),
                               nd::FacilityTargetKind::Intruder, 1, false));
    }
    CHECK(ai.target_count() == nd::kMaxFacilityTargets);
    CHECK_FALSE(
        ai.report_target(entity(9999), tile(0, 0, 0), nd::FacilityTargetKind::Intruder, 1, false));

    ai.clear_devices();
    ai.clear_targets();
    CHECK(ai.device_count() == 0);
    CHECK(ai.target_count() == 0);
  }

  // Узлы тоже имеют потолок, но существующий узел можно вернуть в строй.
  for (std::size_t i = 0; i < nd::kMaxFacilityNodes; ++i) {
    REQUIRE(ai.set_node_online(entity(static_cast<int>(i) + 300), false));
  }
  CHECK_FALSE(ai.set_node_online(entity(399), false));
  REQUIRE(ai.set_node_online(entity(300), true));
  CHECK(ai.node_online(entity(300)));
  CHECK_FALSE(ai.node_online(entity(301)));
}
