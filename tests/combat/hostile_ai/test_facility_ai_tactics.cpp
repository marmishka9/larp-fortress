// tests/combat/hostile_ai/test_facility_ai_tactics.cpp — тактика враждебного
// ИИ (задача M7-HOSTILE-02).
//
// Зона: tests/combat/hostile_ai/** (AGENTS.md §2). Покрытие:
//   * укрытия: точка укрытия снижает множитель попадания по устройству,
//     работает только в радиусе cover_radius_tiles, защита зажимается в 0..1,
//     ёмкость фиксирована и слоты переиспользуются;
//   * фокус огня: турели бьют по одной цели, ручной фокус перебивает
//     автовыбор, стрелок вне дальности фокуса не молчит;
//   * отступление: порог потерь переводит объект в Retreat, огонь
//     прекращается, двери разблокируются, дрон садится; через
//     retreat_hold_ticks объект возвращается в бой;
//   * приказ Cover: огонь только из укрытия, возврат приказа снимает запрет;
//   * детерминизм: две одинаково настроенные машины дают одинаковый digest на
//     каждом тике, включая потери и отступление.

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

// Сценарий для проверки детерминизма: укрытия, две цели, три вида устройств,
// потери и отступление. Одинаковый порядок вызовов обязателен.
void setup_scenario(nd::FacilityAI& ai) {
  nd::FacilityConfig config;
  config.alert_confirm_ticks = 2;
  config.calm_down_ticks = 50;
  config.turret_cooldown_ticks = 3;
  config.turret_range_tiles = 32.0f;
  config.focus_refresh_ticks = 3;
  config.cover_radius_tiles = 1.5f;
  config.retreat_loss_limit = 1;
  config.retreat_hold_ticks = 20;
  ai.configure(config);
  ai.set_core(entity(500), tile(0, 0, 0), 0.0f);

  ai.add_device(nd::FacilityDeviceKind::Door, entity(1), tile(0, 0, 0));
  ai.add_device(nd::FacilityDeviceKind::Turret, entity(2), tile(0, 0, 0));
  ai.add_device(nd::FacilityDeviceKind::Turret, entity(3), tile(6, 0, 0));
  ai.add_device(nd::FacilityDeviceKind::Drone, entity(4), tile(0, 0, 0));
  ai.add_device(nd::FacilityDeviceKind::Siren, entity(5), tile(0, 0, 0));

  ai.add_cover_point(tile(0, 0, 0), 0.6f);
  ai.add_cover_point(tile(6, 0, 0), 0.2f);

  ai.report_target(entity(100), tile(4, 0, 0), nd::FacilityTargetKind::Intruder, 1, false);
  ai.report_target(entity(101), tile(12, 0, 0), nd::FacilityTargetKind::Heavy, 3, true);
}

} // namespace

TEST_CASE("combat_hostile_ai: cover lowers incoming hit chance", "[combat_hostile_ai][cover]") {
  nd::FacilityAI ai;
  nd::FacilityConfig config;
  config.cover_radius_tiles = 1.5f;
  ai.configure(config);
  ai.set_core(entity(50), tile(0, 0, 0), 0.0f);

  const nd::EntityId turret_id = entity(1);
  REQUIRE(ai.add_device(nd::FacilityDeviceKind::Turret, turret_id, tile(0, 0, 0)));

  // Открытая позиция: множитель зажат сверху границей SPEC §12.2.
  ai.tick();
  CHECK(device(ai, turret_id)->cover == nd::kNoFacilityCover);
  CHECK(ai.incoming_hit_factor(turret_id) > 0.97f);

  // Укрытие 0.6 рядом с турелью: шанс попадания по ней падает до ~0.4.
  REQUIRE(ai.add_cover_point(tile(0, 0, 0), 0.6f));
  ai.tick();
  CHECK(device(ai, turret_id)->cover == 0);
  CHECK(device(ai, turret_id)->cover_protection > 0.59f);
  const float covered = ai.incoming_hit_factor(turret_id);
  CHECK(covered < 0.41f);
  CHECK(covered > 0.39f);
  CHECK(covered < ai.incoming_hit_factor(entity(999)));

  // Лучшая точка в радиусе выигрывает, дальняя не учитывается.
  REQUIRE(ai.add_cover_point(tile(9, 0, 0), 0.9f));
  ai.tick();
  CHECK(device(ai, turret_id)->cover_protection > 0.59f);
  CHECK(device(ai, turret_id)->cover_protection < 0.61f);
  CHECK(ai.cover_protection_at(tile(9, 0, 0)) > 0.89f);
  CHECK(ai.cover_protection_at(tile(0, 0, 0)) < 0.61f);

  // Защита зажимается в 0..1, ёмкость фиксирована, слоты переиспользуются.
  nd::FacilityAI bounded;
  for (std::size_t i = 0; i < nd::kMaxFacilityCoverPoints; ++i) {
    REQUIRE(bounded.add_cover_point(tile(static_cast<int>(i), 0, 0), 0.5f));
  }
  CHECK(bounded.cover_point_count() == nd::kMaxFacilityCoverPoints);
  CHECK_FALSE(bounded.add_cover_point(tile(99, 0, 0), 0.5f));

  bounded.clear_cover_points();
  CHECK(bounded.cover_point_count() == 0);
  REQUIRE(bounded.add_cover_point(tile(0, 0, 0), 5.0f));
  REQUIRE(bounded.add_cover_point(tile(1, 0, 0), -1.0f));
  CHECK(bounded.cover_point_at(0)->protection > 0.99f);
  CHECK(bounded.cover_point_at(0)->protection <= 1.0f);
  CHECK(bounded.cover_point_at(1)->protection == 0.0f);
}

TEST_CASE("combat_hostile_ai: focus fire concentrates turrets", "[combat_hostile_ai][focus]") {
  nd::FacilityAI ai;
  nd::FacilityConfig config;
  config.turret_range_tiles = 64.0f;
  config.focus_refresh_ticks = 4;
  ai.configure(config);
  ai.set_core(entity(50), tile(0, 0, 0), 0.0f);

  const nd::EntityId turret_a = entity(1);
  const nd::EntityId turret_b = entity(2);
  const nd::EntityId intruder = entity(10);
  const nd::EntityId heavy = entity(11);
  REQUIRE(ai.add_device(nd::FacilityDeviceKind::Turret, turret_a, tile(0, 0, 0)));
  REQUIRE(ai.add_device(nd::FacilityDeviceKind::Turret, turret_b, tile(4, 0, 0)));
  REQUIRE(ai.report_target(intruder, tile(1, 0, 0), nd::FacilityTargetKind::Intruder, 1, true));
  REQUIRE(ai.report_target(heavy, tile(30, 0, 0), nd::FacilityTargetKind::Heavy, 1, true));

  ai.tick();
  REQUIRE(ai.state() == nd::FacilityState::Defense);
  CHECK(ai.focus_target() == heavy); // вид цели важнее расстояния
  CHECK(device(ai, turret_a)->target == heavy);
  CHECK(device(ai, turret_b)->target == heavy);

  // Ручной фокус перебивает автовыбор на обоих стрелках.
  REQUIRE(ai.set_focus_target(intruder));
  ai.tick();
  CHECK(ai.focus_target() == intruder);
  CHECK(device(ai, turret_a)->target == intruder);
  CHECK(device(ai, turret_b)->target == intruder);

  // Снятие ручного фокуса возвращает автовыбор.
  REQUIRE(ai.set_focus_target(nd::kNoEntity));
  ai.tick();
  CHECK(ai.focus_target() == heavy);

  // Фокус вне дальности стрелка: он бьёт свою ближайшую цель, а не молчит.
  nd::FacilityConfig split_config;
  split_config.turret_range_tiles = 8.0f;
  split_config.focus_refresh_ticks = 1;
  nd::FacilityAI split;
  split.configure(split_config);
  split.set_core(entity(60), tile(0, 0, 0), 0.0f);
  const nd::EntityId near_turret = entity(21);
  const nd::EntityId far_turret = entity(22);
  REQUIRE(split.add_device(nd::FacilityDeviceKind::Turret, near_turret, tile(0, 0, 0)));
  REQUIRE(split.add_device(nd::FacilityDeviceKind::Turret, far_turret, tile(30, 0, 0)));
  REQUIRE(
      split.report_target(entity(30), tile(1, 0, 0), nd::FacilityTargetKind::Intruder, 1, true));
  REQUIRE(split.report_target(entity(31), tile(25, 0, 0), nd::FacilityTargetKind::Heavy, 1, true));
  split.tick();
  CHECK(split.focus_target() == entity(31));
  CHECK(device(split, near_turret)->target == entity(30));
  CHECK(device(split, far_turret)->target == entity(31));

  // Приказ FocusFire включает фокус даже при выключенном конфиге.
  nd::FacilityConfig quiet;
  quiet.focus_fire = false;
  quiet.turret_range_tiles = 64.0f;
  nd::FacilityAI passive;
  passive.configure(quiet);
  passive.set_core(entity(70), tile(0, 0, 0), 0.0f);
  REQUIRE(passive.add_device(nd::FacilityDeviceKind::Turret, entity(41), tile(0, 0, 0)));
  REQUIRE(
      passive.report_target(entity(50), tile(1, 0, 0), nd::FacilityTargetKind::Intruder, 1, true));
  passive.tick();
  CHECK(passive.focus_target() == nd::kNoEntity);

  nd::FacilityAI ordered;
  ordered.configure(quiet);
  ordered.set_core(entity(71), tile(0, 0, 0), 0.0f);
  REQUIRE(ordered.add_device(nd::FacilityDeviceKind::Turret, entity(42), tile(0, 0, 0)));
  REQUIRE(
      ordered.report_target(entity(51), tile(1, 0, 0), nd::FacilityTargetKind::Intruder, 1, true));
  REQUIRE(ordered.set_order(nd::SquadOrder::FocusFire));
  CHECK(ordered.order() == nd::SquadOrder::FocusFire);
  ordered.tick();
  CHECK(ordered.focus_target() == entity(51));
}

TEST_CASE("combat_hostile_ai: losses trigger retreat and return", "[combat_hostile_ai][retreat]") {
  nd::FacilityAI ai;
  nd::FacilityConfig config;
  config.turret_range_tiles = 64.0f;
  config.retreat_loss_limit = 2;
  config.retreat_hold_ticks = 5;
  config.calm_down_ticks = 1000;
  ai.configure(config);
  ai.set_core(entity(50), tile(0, 0, 0), 0.0f);

  const nd::EntityId door_id = entity(1);
  const nd::EntityId turret_a = entity(2);
  const nd::EntityId turret_b = entity(3);
  const nd::EntityId turret_c = entity(4);
  const nd::EntityId drone_id = entity(5);
  REQUIRE(ai.add_device(nd::FacilityDeviceKind::Door, door_id, tile(0, 0, 0)));
  REQUIRE(ai.add_device(nd::FacilityDeviceKind::Turret, turret_a, tile(0, 0, 0)));
  REQUIRE(ai.add_device(nd::FacilityDeviceKind::Turret, turret_b, tile(1, 0, 0)));
  REQUIRE(ai.add_device(nd::FacilityDeviceKind::Turret, turret_c, tile(2, 0, 0)));
  REQUIRE(ai.add_device(nd::FacilityDeviceKind::Drone, drone_id, tile(0, 0, 0)));
  REQUIRE(ai.report_target(entity(100), tile(8, 0, 0), nd::FacilityTargetKind::Intruder, 1, true));

  ai.tick();
  REQUIRE(ai.state() == nd::FacilityState::Defense);
  REQUIRE(device(ai, door_id)->locked);
  REQUIRE(device(ai, drone_id)->active);
  const std::uint32_t actions_before = device(ai, turret_a)->actions;

  REQUIRE(ai.report_device_lost(turret_b));
  CHECK(ai.losses() == 1);
  CHECK(ai.state() == nd::FacilityState::Defense); // порог ещё не достигнут
  CHECK(device(ai, turret_b) == nullptr);
  CHECK_FALSE(ai.report_device_lost(turret_b)); // уже уничтожено

  REQUIRE(ai.report_device_lost(turret_c));
  CHECK(ai.losses() == 2);
  CHECK(ai.state() == nd::FacilityState::Retreat);
  CHECK(nd::facility_retreating(ai.state()));
  CHECK_FALSE(nd::facility_alerted(ai.state()));

  ai.tick();
  CHECK(ai.state() == nd::FacilityState::Retreat);
  CHECK_FALSE(device(ai, door_id)->locked);  // свои уходят
  CHECK_FALSE(device(ai, turret_a)->active); // огонь прекращён
  CHECK(device(ai, turret_a)->actions == actions_before);
  CHECK_FALSE(device(ai, drone_id)->active); // дрон вернулся
  CHECK(device(ai, drone_id)->mission == 0);

  // Через retreat_hold_ticks без новых потерь объект возвращается в строй.
  for (int step = 0; step < 6; ++step) {
    ai.tick();
  }
  CHECK(ai.state() == nd::FacilityState::Defense);
  CHECK(ai.losses() == 0);
  CHECK(device(ai, door_id)->locked);
  CHECK(device(ai, turret_a)->active);

  // Приказ Retreat уводит объект в отступление сразу.
  nd::FacilityAI ordered;
  ordered.configure(config);
  ordered.set_core(entity(60), tile(0, 0, 0), 0.0f);
  REQUIRE(ordered.add_device(nd::FacilityDeviceKind::Turret, entity(6), tile(0, 0, 0)));
  REQUIRE(ordered.set_order(nd::SquadOrder::Retreat));
  CHECK(ordered.order() == nd::SquadOrder::Retreat);
  CHECK(ordered.state() == nd::FacilityState::Retreat);
}

TEST_CASE("combat_hostile_ai: Cover order requires actual cover",
          "[combat_hostile_ai][cover][orders]") {
  nd::FacilityAI ai;
  nd::FacilityConfig config;
  config.turret_range_tiles = 64.0f;
  ai.configure(config);
  ai.set_core(entity(50), tile(0, 0, 0), 0.0f);

  const nd::EntityId open_turret = entity(1);
  const nd::EntityId covered_turret = entity(2);
  REQUIRE(ai.add_device(nd::FacilityDeviceKind::Turret, open_turret, tile(0, 0, 0)));
  REQUIRE(ai.add_device(nd::FacilityDeviceKind::Turret, covered_turret, tile(10, 0, 0)));
  REQUIRE(ai.add_cover_point(tile(10, 0, 0), 0.5f));
  REQUIRE(ai.report_target(entity(100), tile(1, 0, 0), nd::FacilityTargetKind::Intruder, 1, true));

  REQUIRE(ai.set_order(nd::SquadOrder::Cover));
  CHECK(ai.hold_fire_for_cover());
  ai.tick();
  REQUIRE(ai.state() == nd::FacilityState::Defense);
  CHECK(device(ai, open_turret)->cover == nd::kNoFacilityCover);
  CHECK(device(ai, open_turret)->cover_protection == 0.0f);
  CHECK(device(ai, covered_turret)->cover == 0);
  CHECK(device(ai, open_turret)->actions == 0);    // без укрытия огня нет
  CHECK(device(ai, covered_turret)->actions == 1); // из укрытия — можно

  // Возврат к обычному приказу снимает запрет.
  REQUIRE(ai.set_order(nd::SquadOrder::Guard));
  CHECK_FALSE(ai.hold_fire_for_cover());
  ai.tick();
  CHECK(device(ai, open_turret)->actions == 1);
}

TEST_CASE("combat_hostile_ai: identical machines stay identical",
          "[combat_hostile_ai][determinism]") {
  static_assert(std::is_trivially_copyable_v<nd::FacilityAI>,
                "FacilityAI is a value; borrowed handles stay borrowed");

  nd::FacilityAI first;
  nd::FacilityAI second;
  setup_scenario(first);
  setup_scenario(second);
  CHECK(first.digest() == second.digest());

  bool saw_retreat = false;
  bool saw_defense_after_retreat = false;
  for (int step = 0; step < 120; ++step) {
    if (step == 40) {
      // Одинаковые потери на обоих объектах — одинаковое отступление.
      REQUIRE(first.report_device_lost(entity(3)));
      REQUIRE(second.report_device_lost(entity(3)));
    }
    first.tick();
    second.tick();
    REQUIRE(first.digest() == second.digest());

    if (first.state() == nd::FacilityState::Retreat) {
      saw_retreat = true;
    } else if (saw_retreat && first.state() == nd::FacilityState::Defense) {
      saw_defense_after_retreat = true;
    }
  }
  CHECK(saw_retreat);
  CHECK(saw_defense_after_retreat);

  // Копия значения идёт тем же путём, что и оригинал.
  nd::FacilityAI copy = first;
  CHECK(copy.digest() == first.digest());
  copy.tick();
  first.tick();
  CHECK(copy.digest() == first.digest());

  // Пустая машина отличается от обжитого сценария.
  nd::FacilityAI empty;
  CHECK(empty.digest() != first.digest());
}
