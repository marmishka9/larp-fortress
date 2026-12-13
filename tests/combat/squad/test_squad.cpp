// tests/combat/squad/test_squad.cpp — тесты задач M7-SQUAD-01 и M7-SQUAD-02.
//
// Зона: tests/combat/squad/** (AGENTS.md §2). Покрытие:
//   * move выдаёт цель перемещения каждому живому члену, hold не двигает;
//   * focus fire выбирает одну цель и назначает её всем;
//   * retreat уводит отряд в точку сбора и помечает членов routed;
//   * мораль падает от потерь/ранений, ниже порога отряд отступает;
//   * escort идёт за сопровождаемой сущностью, patrol меняет точку, тревога;
//   * (M7-SQUAD-02) выбор цели не зависит от порядка set_enemies;
//   * (M7-SQUAD-02) facing поворачивает слоты строя;
//   * (M7-SQUAD-02) attack ведёт отряд к позиции цели;
//   * (M7-SQUAD-02) потери бьют по морали сильнее с каждой смертью, strength;
//   * (M7-SQUAD-02) один и тот же ввод даёт одинаковое состояние;
//   * жизненный цикл create/destroy не течёт (RAII: всё в SquadSystem).

#include <cstdint>
#include <cstdlib>
#include <vector>

#include "squad.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::EntityId entity(std::uint32_t value) {
  return static_cast<nd::EntityId>(value);
}

nd::Vec3i tile(int x, int y = 0, int z = 0) {
  return nd::Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                   static_cast<std::int16_t>(z)};
}

int tile_distance(int a, int b) {
  return std::abs(a - b);
}

} // namespace

TEST_CASE("combat_squad: move issues a movement goal to every member", "[combat_squad]") {
  nd::SquadSystem system;
  const nd::SquadId id = system.create_squad(nd::SquadFormation::Line);
  REQUIRE(id != nd::kInvalidSquad);

  for (std::uint32_t i = 0; i < 5; ++i) {
    REQUIRE(system.add_member(id, entity(100 + i), nd::SquadRole::Rifleman));
    REQUIRE(system.set_member_position(id, entity(100 + i), tile(0, static_cast<int>(i), 0)));
  }

  const nd::Vec3i order = tile(10, 10, 0);
  REQUIRE(system.set_order(id, nd::SquadOrder::Move, order));
  system.tick();

  const nd::SquadState* state = system.squad(id);
  REQUIRE(state != nullptr);
  CHECK(state->order == nd::SquadOrder::Move);
  CHECK(state->command == nd::SquadCommand::Move);

  int moving = 0;
  for (std::uint32_t i = 0; i < 5; ++i) {
    const nd::SquadMember* member = system.member(id, i);
    REQUIRE(member != nullptr);
    CHECK(member->alive);
    CHECK(member->target == nd::kNoEntity);
    CHECK(member->target_pos.y == order.y);
    CHECK(tile_distance(member->target_pos.x, order.x) <= 2);
    if (member->moving) {
      ++moving;
    }
  }
  CHECK(moving == 5);
}

TEST_CASE("combat_squad: hold keeps members in place", "[combat_squad]") {
  nd::SquadSystem system;
  const nd::SquadId id = system.create_squad(nd::SquadFormation::Column);
  REQUIRE(id != nd::kInvalidSquad);

  const nd::Vec3i positions[3] = {tile(1, 2, 0), tile(4, 5, 0), tile(7, 8, 0)};
  for (std::uint32_t i = 0; i < 3; ++i) {
    REQUIRE(system.add_member(id, entity(200 + i), nd::SquadRole::Rifleman));
    REQUIRE(system.set_member_position(id, entity(200 + i), positions[i]));
  }

  REQUIRE(system.set_order(id, nd::SquadOrder::Hold, tile(50, 50, 0)));
  system.tick();

  for (std::uint32_t i = 0; i < 3; ++i) {
    const nd::SquadMember* member = system.member(id, i);
    REQUIRE(member != nullptr);
    CHECK(member->pos.x == positions[i].x);
    CHECK(member->pos.y == positions[i].y);
    CHECK(nd::tile_equal(member->target_pos, member->pos));
    CHECK_FALSE(member->moving);
    CHECK(member->target == nd::kNoEntity);
  }
}

TEST_CASE("combat_squad: focus fire chooses and shares one target", "[combat_squad]") {
  nd::SquadSystem system;
  const nd::SquadId id = system.create_squad(nd::SquadFormation::Line);
  REQUIRE(id != nd::kInvalidSquad);

  for (std::uint32_t i = 0; i < 3; ++i) {
    REQUIRE(system.add_member(id, entity(300 + i), nd::SquadRole::Rifleman));
    REQUIRE(system.set_member_position(id, entity(300 + i), tile(static_cast<int>(i), 0, 0)));
  }

  const nd::EntityId near_enemy = entity(5001);
  const nd::EntityId far_enemy = entity(5002);
  system.set_enemies(
      {nd::EnemyContact{near_enemy, tile(5, 0, 0)}, nd::EnemyContact{far_enemy, tile(40, 0, 0)}});

  REQUIRE(system.set_order(id, nd::SquadOrder::FocusFire, tile(0, 0, 0)));
  system.tick();

  const nd::SquadState* state = system.squad(id);
  REQUIRE(state != nullptr);
  CHECK(state->focus_target == near_enemy);
  for (std::uint32_t i = 0; i < 3; ++i) {
    const nd::SquadMember* member = system.member(id, i);
    REQUIRE(member != nullptr);
    CHECK(member->target == near_enemy);
  }

  REQUIRE(system.set_focus_target(id, far_enemy));
  system.tick();
  for (std::uint32_t i = 0; i < 3; ++i) {
    const nd::SquadMember* member = system.member(id, i);
    REQUIRE(member != nullptr);
    CHECK(member->target == far_enemy);
  }
}

TEST_CASE("combat_squad: retreat moves the squad to the rally point", "[combat_squad]") {
  nd::SquadSystem system;
  const nd::SquadId id = system.create_squad(nd::SquadFormation::Line);
  REQUIRE(id != nd::kInvalidSquad);

  for (std::uint32_t i = 0; i < 4; ++i) {
    REQUIRE(system.add_member(id, entity(400 + i), nd::SquadRole::Rifleman));
    REQUIRE(system.set_member_position(id, entity(400 + i), tile(static_cast<int>(i), 0, 0)));
  }

  const nd::Vec3i rally = tile(0, 20, 0);
  REQUIRE(system.set_order(id, nd::SquadOrder::Retreat, rally));
  system.tick();

  const nd::SquadState* state = system.squad(id);
  REQUIRE(state != nullptr);
  CHECK(state->routed);
  CHECK(state->command == nd::SquadCommand::Retreat);
  CHECK(system.routed(id));

  for (std::uint32_t i = 0; i < 4; ++i) {
    const nd::SquadMember* member = system.member(id, i);
    REQUIRE(member != nullptr);
    CHECK(member->routed);
    CHECK(member->moving);
    CHECK(member->target == nd::kNoEntity);
    CHECK(member->target_pos.y == rally.y);
  }
}

TEST_CASE("combat_squad: casualties lower morale and break the squad", "[combat_squad]") {
  nd::SquadSystem system;
  const nd::SquadId id = system.create_squad(nd::SquadFormation::Line);
  REQUIRE(id != nd::kInvalidSquad);

  for (std::uint32_t i = 0; i < 6; ++i) {
    REQUIRE(system.add_member(id, entity(600 + i), nd::SquadRole::Rifleman));
    REQUIRE(system.set_member_position(id, entity(600 + i), tile(static_cast<int>(i), 0, 0)));
  }

  REQUIRE(system.set_order(id, nd::SquadOrder::Move, tile(10, 0, 0)));
  system.tick();

  CHECK(system.morale(id) == nd::kSquadMoraleMax);

  REQUIRE(system.report_wounded(id, entity(600), 2));
  CHECK(system.morale(id) < nd::kSquadMoraleMax);
  CHECK_FALSE(system.routed(id));

  REQUIRE(system.report_casualty(id, entity(601)));
  REQUIRE(system.report_casualty(id, entity(602)));
  REQUIRE(system.report_casualty(id, entity(603)));

  const nd::SquadState* state = system.squad(id);
  REQUIRE(state != nullptr);
  CHECK(state->losses == 3);
  CHECK(state->morale < nd::kSquadRoutMorale);
  CHECK(system.routed(id));
  CHECK(state->command == nd::SquadCommand::Retreat);
  CHECK(state->order == nd::SquadOrder::Retreat);

  system.tick();
  for (std::uint32_t i = 0; i < state->member_count; ++i) {
    const nd::SquadMember* member = system.member(id, i);
    REQUIRE(member != nullptr);
    CHECK(member->target == nd::kNoEntity);
    if (member->alive) {
      CHECK(member->routed);
    } else {
      CHECK_FALSE(member->alive);
    }
  }
}

TEST_CASE("combat_squad: escort follows a tracked entity", "[combat_squad]") {
  nd::SquadSystem system;
  const nd::SquadId id = system.create_squad(nd::SquadFormation::Line);
  REQUIRE(id != nd::kInvalidSquad);

  for (std::uint32_t i = 0; i < 2; ++i) {
    REQUIRE(system.add_member(id, entity(700 + i), nd::SquadRole::Rifleman));
    REQUIRE(system.set_member_position(id, entity(700 + i), tile(static_cast<int>(i), 0, 0)));
  }

  const nd::EntityId caravan = entity(9001);
  system.set_entity_position(caravan, tile(30, 5, 0));
  REQUIRE(system.set_escort_target(id, caravan));
  system.tick();

  const nd::SquadState* state = system.squad(id);
  REQUIRE(state != nullptr);
  CHECK(state->command == nd::SquadCommand::Escort);
  for (std::uint32_t i = 0; i < 2; ++i) {
    const nd::SquadMember* member = system.member(id, i);
    REQUIRE(member != nullptr);
    CHECK(member->target_pos.y == 5);
    CHECK(tile_distance(member->target_pos.x, 30) <= 1);
  }

  system.set_entity_position(caravan, tile(40, 5, 0));
  system.tick();
  for (std::uint32_t i = 0; i < 2; ++i) {
    const nd::SquadMember* member = system.member(id, i);
    REQUIRE(member != nullptr);
    CHECK(tile_distance(member->target_pos.x, 40) <= 1);
  }
}

TEST_CASE("combat_squad: patrol alternates points and alarm is reported", "[combat_squad]") {
  nd::SquadSystem system;
  const nd::SquadId id = system.create_squad(nd::SquadFormation::Line);
  REQUIRE(id != nd::kInvalidSquad);

  for (std::uint32_t i = 0; i < 2; ++i) {
    REQUIRE(system.add_member(id, entity(800 + i), nd::SquadRole::Rifleman));
    REQUIRE(system.set_member_position(id, entity(800 + i), tile(0, 0, 0)));
  }

  REQUIRE(system.set_patrol(id, tile(0, 0, 0), tile(10, 0, 0)));
  system.tick();

  const nd::SquadState* state = system.squad(id);
  REQUIRE(state != nullptr);
  CHECK(state->command == nd::SquadCommand::Patrol);
  for (std::uint32_t i = 0; i < 2; ++i) {
    const nd::SquadMember* member = system.member(id, i);
    REQUIRE(member != nullptr);
    CHECK(tile_distance(member->target_pos.x, 0) <= 1);
  }

  REQUIRE(system.set_alarm(id, true));
  CHECK(state->alarm);

  for (std::uint32_t t = 0; t < nd::kSquadPatrolDwellTicks; ++t) {
    system.tick();
  }
  for (std::uint32_t i = 0; i < 2; ++i) {
    const nd::SquadMember* member = system.member(id, i);
    REQUIRE(member != nullptr);
    CHECK(tile_distance(member->target_pos.x, 10) <= 1);
  }
}

TEST_CASE("combat_squad: target choice ignores enemy list order", "[combat_squad]") {
  auto target_for = [](const std::vector<nd::EnemyContact>& enemies) -> nd::EntityId {
    nd::SquadSystem system;
    const nd::SquadId id = system.create_squad(nd::SquadFormation::Line);
    REQUIRE(id != nd::kInvalidSquad);
    REQUIRE(system.add_member(id, entity(1000), nd::SquadRole::Rifleman));
    REQUIRE(system.set_member_position(id, entity(1000), tile(0, 0, 0)));
    system.set_enemies(enemies);
    REQUIRE(system.set_order(id, nd::SquadOrder::Attack, tile(0, 0, 0)));
    system.tick();
    const nd::SquadMember* member = system.member(id, 0);
    REQUIRE(member != nullptr);
    return member->target;
  };

  // Два врага на равной дистанции: побеждает меньший EntityId (5001), а не
  // первый в списке.
  const std::vector<nd::EnemyContact> forward = {nd::EnemyContact{entity(5002), tile(5, 0, 0)},
                                                 nd::EnemyContact{entity(5001), tile(0, 5, 0)}};
  const std::vector<nd::EnemyContact> reversed = {nd::EnemyContact{entity(5001), tile(0, 5, 0)},
                                                  nd::EnemyContact{entity(5002), tile(5, 0, 0)}};

  CHECK(target_for(forward) == entity(5001));
  CHECK(target_for(reversed) == entity(5001));
}

TEST_CASE("combat_squad: facing rotates formation slots", "[combat_squad]") {
  nd::SquadSystem system;
  const nd::SquadId id = system.create_squad(nd::SquadFormation::Line);
  REQUIRE(id != nd::kInvalidSquad);

  for (std::uint32_t i = 0; i < 3; ++i) {
    REQUIRE(system.add_member(id, entity(1100 + i), nd::SquadRole::Rifleman));
    REQUIRE(system.set_member_position(id, entity(1100 + i), tile(0, 0, 0)));
  }

  REQUIRE(system.set_order(id, nd::SquadOrder::Move, tile(10, 10, 0)));
  system.tick();

  REQUIRE(system.set_facing(id, nd::SquadFacing::South));
  system.tick();

  const nd::SquadState* state = system.squad(id);
  REQUIRE(state != nullptr);
  CHECK(state->facing == nd::SquadFacing::South);
  for (std::uint32_t i = 0; i < 3; ++i) {
    const nd::SquadMember* member = system.member(id, i);
    REQUIRE(member != nullptr);
    CHECK(member->target_pos.x == 10);
    CHECK(member->target_pos.y >= 9);
    CHECK(member->target_pos.y <= 11);
  }

  REQUIRE(system.set_facing(id, nd::SquadFacing::West));
  system.tick();
  for (std::uint32_t i = 0; i < 3; ++i) {
    const nd::SquadMember* member = system.member(id, i);
    REQUIRE(member != nullptr);
    CHECK(member->target_pos.y == 10);
    CHECK(member->target_pos.x >= 9);
    CHECK(member->target_pos.x <= 11);
  }

  CHECK_FALSE(system.set_facing(id, nd::SquadFacing::Count));
}

TEST_CASE("combat_squad: attack advances toward the chosen target", "[combat_squad]") {
  nd::SquadSystem system;
  const nd::SquadId id = system.create_squad(nd::SquadFormation::Line);
  REQUIRE(id != nd::kInvalidSquad);

  for (std::uint32_t i = 0; i < 2; ++i) {
    REQUIRE(system.add_member(id, entity(1200 + i), nd::SquadRole::Rifleman));
    REQUIRE(system.set_member_position(id, entity(1200 + i), tile(0, static_cast<int>(i), 0)));
  }

  system.set_enemies({nd::EnemyContact{entity(5201), tile(6, 0, 0)}});
  REQUIRE(system.set_order(id, nd::SquadOrder::Attack, tile(0, 0, 0)));
  system.tick();

  for (std::uint32_t i = 0; i < 2; ++i) {
    const nd::SquadMember* member = system.member(id, i);
    REQUIRE(member != nullptr);
    CHECK(member->target == entity(5201));
    CHECK(member->target_pos.y == 0);
    CHECK(member->target_pos.x >= 6);
    CHECK(member->target_pos.x <= 7);
    CHECK(member->moving);
  }
}

TEST_CASE("combat_squad: losses accelerate morale decay and report strength", "[combat_squad]") {
  nd::SquadSystem system;
  const nd::SquadId id = system.create_squad(nd::SquadFormation::Line);
  REQUIRE(id != nd::kInvalidSquad);

  for (std::uint32_t i = 0; i < 6; ++i) {
    REQUIRE(system.add_member(id, entity(1300 + i), nd::SquadRole::Rifleman));
    REQUIRE(system.set_member_position(id, entity(1300 + i), tile(static_cast<int>(i), 0, 0)));
  }
  REQUIRE(system.set_order(id, nd::SquadOrder::Hold, tile(0, 0, 0)));

  CHECK(system.alive_count(id) == 6);
  CHECK(system.strength_ratio(id) == 100);
  CHECK_FALSE(system.wiped(id));

  REQUIRE(system.report_casualty(id, entity(1300)));
  CHECK(system.morale(id) == 75); // 25
  CHECK(system.alive_count(id) == 5);
  CHECK(system.strength_ratio(id) == 83);

  REQUIRE(system.report_casualty(id, entity(1301)));
  CHECK(system.morale(id) == 47); // 25 + 3

  REQUIRE(system.report_casualty(id, entity(1302)));
  CHECK(system.morale(id) == 16); // 25 + 6
  CHECK(system.routed(id));
  CHECK(system.alive_count(id) == 3);
  CHECK(system.strength_ratio(id) == 50);

  REQUIRE(system.report_casualty(id, entity(1303)));
  REQUIRE(system.report_casualty(id, entity(1304)));
  REQUIRE(system.report_casualty(id, entity(1305)));

  const nd::SquadState* state = system.squad(id);
  REQUIRE(state != nullptr);
  CHECK(state->losses == 6);
  CHECK(system.morale(id) == 0);
  CHECK(system.alive_count(id) == 0);
  CHECK(system.strength_ratio(id) == 0);
  CHECK(system.wiped(id));
}

TEST_CASE("combat_squad: identical orders replay to identical state", "[combat_squad]") {
  auto run = [](nd::SquadSystem& system) -> nd::SquadId {
    const nd::SquadId id = system.create_squad(nd::SquadFormation::Wedge);
    REQUIRE(id != nd::kInvalidSquad);
    for (std::uint32_t i = 0; i < 6; ++i) {
      REQUIRE(system.add_member(id, entity(1400 + i), static_cast<nd::SquadRole>(i % 4U)));
      REQUIRE(system.set_member_position(id, entity(1400 + i),
                                         tile(static_cast<int>(i), static_cast<int>(i % 2U), 0)));
    }
    system.set_enemies({nd::EnemyContact{entity(5401), tile(8, 4, 0)},
                        nd::EnemyContact{entity(5402), tile(3, 9, 0)}});
    REQUIRE(system.set_order(id, nd::SquadOrder::Attack, tile(2, 2, 0)));
    for (int t = 0; t < 10; ++t) {
      system.tick();
    }
    REQUIRE(system.set_command(id, nd::SquadCommand::Hold, tile(2, 2, 0)));
    for (int t = 0; t < 5; ++t) {
      system.tick();
    }
    REQUIRE(system.set_command(id, nd::SquadCommand::Retreat, tile(0, 20, 0)));
    for (int t = 0; t < 10; ++t) {
      system.tick();
    }
    return id;
  };

  nd::SquadSystem first;
  nd::SquadSystem second;
  const nd::SquadId first_id = run(first);
  const nd::SquadId second_id = run(second);

  const nd::SquadState* a = first.squad(first_id);
  const nd::SquadState* b = second.squad(second_id);
  REQUIRE(a != nullptr);
  REQUIRE(b != nullptr);
  CHECK(a->member_count == b->member_count);
  CHECK(a->order == b->order);
  CHECK(a->command == b->command);
  CHECK(a->formation == b->formation);
  CHECK(a->facing == b->facing);
  CHECK(a->morale == b->morale);
  CHECK(a->cohesion == b->cohesion);
  CHECK(a->losses == b->losses);
  CHECK(a->alarm == b->alarm);
  CHECK(a->routed == b->routed);
  CHECK(first.tick_count() == second.tick_count());

  for (std::size_t i = 0; i < a->member_count; ++i) {
    const nd::SquadMember* ma = first.member(first_id, i);
    const nd::SquadMember* mb = second.member(second_id, i);
    REQUIRE(ma != nullptr);
    REQUIRE(mb != nullptr);
    CHECK(ma->entity == mb->entity);
    CHECK(ma->role == mb->role);
    CHECK(nd::tile_equal(ma->pos, mb->pos));
    CHECK(nd::tile_equal(ma->target_pos, mb->target_pos));
    CHECK(ma->target == mb->target);
    CHECK(ma->alive == mb->alive);
    CHECK(ma->routed == mb->routed);
    CHECK(ma->moving == mb->moving);
  }
}

TEST_CASE("combat_squad: create/destroy lifecycle does not leak", "[combat_squad]") {
  for (int cycle = 0; cycle < 16; ++cycle) {
    nd::SquadSystem system;
    for (std::uint16_t s = 0; s < nd::kMaxSquads; ++s) {
      const nd::SquadId id = system.create_squad(static_cast<nd::SquadFormation>(s % 5U));
      REQUIRE(id != nd::kInvalidSquad);
      for (std::uint32_t i = 0; i < nd::kMaxSquadMembers; ++i) {
        const std::uint32_t serial = 100000U + static_cast<std::uint32_t>(cycle) * 10000U +
                                     static_cast<std::uint32_t>(s) * 10U + i;
        CHECK(system.add_member(id, entity(serial), static_cast<nd::SquadRole>(i % 6U)));
      }
    }
    CHECK(system.create_squad() == nd::kInvalidSquad);
    for (std::uint16_t s = 1; s <= nd::kMaxSquads; ++s) {
      CHECK(system.destroy_squad(s));
    }
    CHECK(system.squad(1) == nullptr);
  }
}
