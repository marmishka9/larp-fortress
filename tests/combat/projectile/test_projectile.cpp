// tests/combat/projectile/test_projectile.cpp — тесты задачи M7-BALLISTICS-01.
//
// Зона: tests/combat/projectile/** (AGENTS.md §2).
//
// Покрытие:
//   * прямой выстрел в стену: снаряд останавливается, DamageEvent не создаётся;
//   * быстрый снаряд не «телепортируется» сквозь тайловую стену (swept-ray);
//   * попадание в тело: часть тела из Body, слой ткани из BodyPart::tissues,
//     энергия/проникновение/источник в DamageEvent;
//   * выбор части детерминирован по сиду системы;
//   * гравитация роняет снаряд, дальность и выход из мира снимают его;
//   * настильный удар даёт рикошет, отвесный — остановку; лимит отскоков;
//   * броня: не пробита — нет события; пробита — меньше энергии, глубже/мельче
//     слой; сравнение слоёв «с бронёй» и «без»;
//   * укрытие: нижняя часть силуэта закрыта, верхняя — поражается;
//   * подавление от пролёта рядом и его затухание;
//   * 200 снарядов × 20 Гц не выходят из бюджета (p95; docs/PERFORMANCE.md §2:
//     «Бой и снаряды» — 4 мс, Debug — 10 мс);
//   * циклы spawn/tick/reset не оставляют состояния (RAII; ASan-прогон в CI
//     подтверждает отсутствие утечек).
//
// Все проверки — обычные сравнения: тесты собираются и с Catch2, и с
// fallback-раннером tests/integration/mini_test.hpp.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "ballistics.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace combat = nd::combat;

namespace {

using Clock = std::chrono::steady_clock;

nd::Vec3f vec(float x, float y, float z) {
  nd::Vec3f value{};
  value.x = x;
  value.y = y;
  value.z = z;
  return value;
}

bool near(float actual, float expected, float epsilon) {
  return std::fabs(actual - expected) <= epsilon;
}

nd::World make_world(int size_x, int size_y, int size_z) {
  nd::World world;
  world.size = nd::Vec3i{static_cast<std::int16_t>(size_x), static_cast<std::int16_t>(size_y),
                         static_cast<std::int16_t>(size_z)};
  return world;
}

void add_wall_plane_x(nd::World& world, int tile_x) {
  const auto tx = static_cast<std::int16_t>(tile_x);
  for (int y = 0; y < world.size.y; ++y) {
    for (int z = 0; z < world.size.z; ++z) {
      nd::Tile& tile =
          world.at(nd::Vec3i{tx, static_cast<std::int16_t>(y), static_cast<std::int16_t>(z)});
      tile.type = combat::kTileTypeWall;
      tile.flags = static_cast<std::uint16_t>(tile.flags | combat::kTileFlagBlocking);
    }
  }
}

// Тело из трёх частей с одинаковыми слоями (v0.1: кожа, жир, мышца, фасция,
// хрящ, кость). Суммарная толщина 0.069 м — глубина 0.30 м пробивает насквозь.
constexpr float kLayerThickness[6] = {0.002f, 0.01f, 0.03f, 0.005f, 0.002f, 0.02f};

nd::Body make_body() {
  nd::Body body;
  body.plan = 1;
  const nd::BodyPartId ids[3] = {1, 2, 3};
  const float sizes[3] = {3.0f, 1.0f, 2.0f};
  for (int i = 0; i < 3; ++i) {
    nd::BodyPart part;
    part.id = ids[i];
    part.size = sizes[i];
    part.tissue_count = nd::kDefaultTissueLayerCount;
    for (std::size_t layer = 0; layer < 6; ++layer) {
      part.tissues[layer].thickness_m = kLayerThickness[layer];
    }
    body.parts.push_back(part);
  }
  return body;
}

combat::BallisticsConfig still_config() {
  combat::BallisticsConfig config;
  config.gravity = vec(0.0f, 0.0f, 0.0f);
  config.air_drag_per_s = 0.0f;
  return config;
}

nd::Projectile make_shot(nd::Vec3f pos, nd::Vec3f direction, float speed, float mass = 0.008f,
                         float penetration = 1.0f) {
  const float len =
      std::sqrt(direction.x * direction.x + direction.y * direction.y + direction.z * direction.z);
  nd::Projectile projectile;
  projectile.pos = pos;
  projectile.prev = pos;
  projectile.vel =
      vec(direction.x / len * speed, direction.y / len * speed, direction.z / len * speed);
  projectile.mass = mass;
  projectile.penetration = penetration;
  projectile.energy_j = 0.5f * mass * speed * speed;
  return projectile;
}

combat::BallisticTarget make_target(nd::EntityId id, nd::Vec3f center, const nd::Body* body) {
  combat::BallisticTarget target;
  target.id = id;
  target.center = center;
  target.half_extent = vec(0.3f, 0.3f, 0.9f);
  target.body = body;
  return target;
}

// Прогоняет систему, пока снаряды не кончатся (не больше `max_ticks`).
void run_until_empty(combat::BallisticsSystem& system, const nd::World& world, int max_ticks) {
  for (int tick = 0; tick < max_ticks && !system.projectiles().empty(); ++tick) {
    system.tick(world);
  }
}

} // namespace

TEST_CASE("combat_projectile: a wall stops the round without a DamageEvent",
          "[combat_projectile]") {
  nd::World world = make_world(32, 32, 32);
  add_wall_plane_x(world, 8); // тайлы x=8 — стена в метрах [16, 18)
  const nd::Body body = make_body();

  combat::BallisticsSystem system(still_config());
  system.add_target(
      make_target(static_cast<nd::EntityId>(4u), combat::tile_center_m({11, 5, 5}), &body));
  system.spawn(make_shot(combat::tile_center_m({1, 5, 5}), vec(1.0f, 0.0f, 0.0f), 100.0f));

  run_until_empty(system, world, 20);

  REQUIRE(system.events().empty());
  REQUIRE(system.projectiles().empty());
  REQUIRE(system.stats().impacts == 1u);
  REQUIRE(system.stats().damage_events == 0u);
  REQUIRE(system.stats().active == 0u);
}

TEST_CASE("combat_projectile: a fast round cannot tunnel through a one-tile wall",
          "[combat_projectile]") {
  nd::World world = make_world(32, 32, 32);
  add_wall_plane_x(world, 8);
  const nd::Body body = make_body();

  // 400 м/с = 20 м за тик: без swept-ray снаряд оказался бы за стеной и за
  // целью (цель стоит на x = 23 м).
  combat::BallisticsSystem blocked(still_config());
  blocked.add_target(
      make_target(static_cast<nd::EntityId>(5u), combat::tile_center_m({11, 5, 5}), &body));
  blocked.spawn(make_shot(combat::tile_center_m({1, 5, 5}), vec(1.0f, 0.0f, 0.0f), 400.0f));
  run_until_empty(blocked, world, 5);
  REQUIRE(blocked.events().empty());
  REQUIRE(blocked.stats().impacts == 1u);

  // Контроль: без стены тот же выстрел попадает в цель.
  nd::World open = make_world(32, 32, 32);
  combat::BallisticsSystem free_shot(still_config());
  free_shot.add_target(
      make_target(static_cast<nd::EntityId>(5u), combat::tile_center_m({11, 5, 5}), &body));
  free_shot.spawn(make_shot(combat::tile_center_m({1, 5, 5}), vec(1.0f, 0.0f, 0.0f), 400.0f));
  run_until_empty(free_shot, open, 5);
  REQUIRE(free_shot.events().size() == 1u);
}

TEST_CASE("combat_projectile: a body hit resolves part, tissue layer, energy and source",
          "[combat_projectile]") {
  nd::World world = make_world(32, 32, 32);
  const nd::Body body = make_body();
  const nd::EntityId target_id = static_cast<nd::EntityId>(7u);

  combat::BallisticsSystem system(still_config());
  system.add_target(make_target(target_id, vec(10.0f, 10.0f, 5.0f), &body));
  const nd::Vec3f origin = vec(0.0f, 10.0f, 5.0f);
  system.spawn(make_shot(origin, vec(1.0f, 0.0f, 0.0f), 200.0f));

  system.tick(world);

  REQUIRE(system.events().size() == 1u);
  const nd::DamageEvent& event = system.events().front();
  REQUIRE(event.target == target_id);
  REQUIRE(event.type == nd::WoundType::Gunshot);
  REQUIRE(event.part >= 1u);
  REQUIRE(event.part <= 3u);
  REQUIRE(event.tissue_layer != nd::kNoTissueLayer);
  REQUIRE(event.tissue_layer < nd::kDefaultTissueLayerCount);
  // 0.5 * 0.008 кг * 200^2 = 160 Дж; брони нет, penetration = 1.
  REQUIRE(near(event.energy_j, 160.0f, 0.5f));
  REQUIRE(near(event.penetration, 1.0f, 0.001f));
  const nd::Vec3i expected_from = combat::tile_of(origin);
  REQUIRE(event.from.x == expected_from.x);
  REQUIRE(event.from.y == expected_from.y);
  REQUIRE(event.from.z == expected_from.z);
  REQUIRE(system.projectiles().empty());
  REQUIRE(system.stats().damage_events == 1u);

  // Сквозное пробитие (penetration 1 -> глубина 0.30 м) остаётся на самом
  // глубоком слое, а не «угадывает» внешний.
  const std::uint8_t deepest = combat::tissue_layer_at(body.parts.front(), 0.30f);
  REQUIRE(deepest == 5u);
  REQUIRE(combat::tissue_layer_at(body.parts.front(), 0.0f) == nd::kNoTissueLayer);
  REQUIRE(combat::tissue_layer_at(body.parts.front(), 0.03f) == 1u);
  REQUIRE(combat::tissue_layer_at(body.parts.front(), 0.001f) == 0u);
}

TEST_CASE("combat_projectile: body part selection is deterministic for the same seed",
          "[combat_projectile]") {
  nd::World world = make_world(32, 32, 32);
  const nd::Body body = make_body();

  combat::BallisticsSystem first(still_config());
  combat::BallisticsSystem second(still_config());

  auto run = [&](combat::BallisticsSystem& system, std::vector<nd::BodyPartId>& parts) {
    system.add_target(make_target(static_cast<nd::EntityId>(9u), vec(10.0f, 10.0f, 5.0f), &body));
    for (int shot = 0; shot < 8; ++shot) {
      system.spawn(make_shot(vec(0.0f, 10.0f, 5.0f), vec(1.0f, 0.0f, 0.0f), 200.0f));
      system.tick(world);
      REQUIRE(system.events().size() == 1u);
      parts.push_back(system.events().front().part);
    }
  };

  std::vector<nd::BodyPartId> first_parts;
  std::vector<nd::BodyPartId> second_parts;
  run(first, first_parts);
  run(second, second_parts);

  REQUIRE(first_parts.size() == 8u);
  REQUIRE(second_parts.size() == 8u);
  REQUIRE(first_parts == second_parts);
  for (std::size_t i = 0; i < first.events().size(); ++i) {
    REQUIRE(first.events()[i].part == second.events()[i].part);
    REQUIRE(first.events()[i].tissue_layer == second.events()[i].tissue_layer);
  }
}

TEST_CASE("combat_projectile: gravity drops the round and range retires it",
          "[combat_projectile]") {
  nd::World world = make_world(64, 64, 64);

  combat::BallisticsConfig falling = still_config();
  falling.gravity = vec(0.0f, 0.0f, -9.81f);
  combat::BallisticsSystem with_gravity(falling);
  with_gravity.spawn(make_shot(vec(4.0f, 4.0f, 100.0f), vec(1.0f, 0.0f, 0.0f), 50.0f));
  for (int tick = 0; tick < 20; ++tick) {
    REQUIRE(with_gravity.projectiles().size() == 1u);
    with_gravity.tick(world);
  }
  REQUIRE(with_gravity.projectiles().size() == 1u);
  const float drop = 100.0f - with_gravity.projectiles().front().projectile.pos.z;
  // 0.5 * 9.81 * 1^2 ~= 4.9 м; допуск на трапецию интегрирования.
  REQUIRE(drop > 4.5f);
  REQUIRE(drop < 5.3f);

  combat::BallisticsSystem flat(still_config());
  flat.spawn(make_shot(vec(4.0f, 4.0f, 100.0f), vec(1.0f, 0.0f, 0.0f), 50.0f));
  for (int tick = 0; tick < 20; ++tick) {
    flat.tick(world);
  }
  REQUIRE(flat.projectiles().size() == 1u);
  REQUIRE(near(flat.projectiles().front().projectile.pos.z, 100.0f, 0.01f));

  combat::BallisticsConfig short_range = still_config();
  short_range.max_range_m = 5.0f;
  combat::BallisticsSystem retired(short_range);
  retired.spawn(make_shot(vec(4.0f, 4.0f, 100.0f), vec(1.0f, 0.0f, 0.0f), 50.0f));
  std::uint32_t expired = 0;
  for (int tick = 0; tick < 4 && !retired.projectiles().empty(); ++tick) {
    retired.tick(world);
    if (retired.projectiles().empty()) {
      expired = retired.stats().expired;
    }
  }
  REQUIRE(retired.projectiles().empty());
  REQUIRE(expired == 1u);
  REQUIRE(retired.events().empty());
}

TEST_CASE("combat_projectile: a grazing hit ricochets and a head-on hit stops",
          "[combat_projectile]") {
  nd::World world = make_world(32, 32, 32);
  add_wall_plane_x(world, 8); // грань стены x = 16 м, нормаль -x

  combat::BallisticsConfig config = still_config();
  config.restitution = 0.45f;
  config.max_ricochets = 2;

  combat::BallisticsSystem bouncing(config);
  // Направление почти вдоль стены: cos падения 0.15 < 0.259 (75°).
  bouncing.spawn(make_shot(vec(15.5f, 11.0f, 13.75f), vec(0.15f, 1.0f, 0.0f), 100.0f));
  bouncing.tick(world);

  REQUIRE(bouncing.events().empty());
  REQUIRE(bouncing.projectiles().size() == 1u);
  REQUIRE(bouncing.stats().ricochets == 1u);
  REQUIRE(bouncing.stats().impacts == 0u);
  REQUIRE(bouncing.projectiles().front().ricochets == 1u);
  REQUIRE(bouncing.projectiles().front().projectile.vel.x < 0.0f);
  REQUIRE(bouncing.projectiles().front().projectile.vel.y > 0.0f);
  REQUIRE(bouncing.projectiles().front().projectile.pos.x < 16.0f);

  // Отскоков не разрешено: тот же выстрел останавливается о стену.
  combat::BallisticsConfig no_bounce = config;
  no_bounce.max_ricochets = 0;
  combat::BallisticsSystem stopping(no_bounce);
  stopping.spawn(make_shot(vec(15.5f, 11.0f, 13.75f), vec(0.15f, 1.0f, 0.0f), 100.0f));
  stopping.tick(world);
  REQUIRE(stopping.projectiles().empty());
  REQUIRE(stopping.stats().impacts == 1u);
  REQUIRE(stopping.stats().ricochets == 0u);
}

TEST_CASE("combat_projectile: armour stops weak rounds and reduces penetration and energy",
          "[combat_projectile]") {
  nd::World world = make_world(32, 32, 32);
  const nd::Body body = make_body();
  const nd::EntityId target_id = static_cast<nd::EntityId>(11u);
  const nd::Vec3f center = vec(10.0f, 10.0f, 5.0f);

  auto fire = [&](combat::BallisticsSystem& system, float penetration, float armor) {
    combat::BallisticTarget target = make_target(target_id, center, &body);
    target.armor_resistance = armor;
    system.add_target(target);
    system.spawn(
        make_shot(vec(0.0f, 10.0f, 5.0f), vec(1.0f, 0.0f, 0.0f), 200.0f, 0.008f, penetration));
    system.tick(world);
  };

  // Броня 0.8 против penetration 0.5: пробития нет, события тоже.
  combat::BallisticsSystem stopped(still_config());
  fire(stopped, 0.5f, 0.8f);
  REQUIRE(stopped.events().empty());
  REQUIRE(stopped.stats().armor_stops == 1u);

  // Броня 0.5 против penetration 1.0: остаётся 0.5 и половина энергии.
  combat::BallisticsSystem armored(still_config());
  armored.add_target(make_target(target_id, center, &body));
  armored.target(target_id)->armor_resistance = 0.5f;
  armored.spawn(make_shot(vec(0.0f, 10.0f, 5.0f), vec(1.0f, 0.0f, 0.0f), 200.0f, 0.008f, 1.0f));
  armored.tick(world);
  REQUIRE(armored.events().size() == 1u);
  REQUIRE(near(armored.events().front().penetration, 0.5f, 0.001f));
  REQUIRE(near(armored.events().front().energy_j, 80.0f, 0.5f));

  // Та же пуля без брони оставляет 0.2 и глубокий слой.
  combat::BallisticsSystem bare(still_config());
  fire(bare, 0.2f, 0.0f);
  REQUIRE(bare.events().size() == 1u);
  REQUIRE(near(bare.events().front().penetration, 0.2f, 0.001f));
  const std::uint8_t bare_layer = bare.events().front().tissue_layer;

  // Броня 0.1 съедает часть проникновения: слой мельче, энергии меньше.
  combat::BallisticsSystem partial(still_config());
  partial.add_target(make_target(target_id, center, &body));
  partial.target(target_id)->armor_resistance = 0.1f;
  partial.spawn(make_shot(vec(0.0f, 10.0f, 5.0f), vec(1.0f, 0.0f, 0.0f), 200.0f, 0.008f, 0.2f));
  partial.tick(world);
  REQUIRE(partial.events().size() == 1u);
  REQUIRE(near(partial.events().front().penetration, 0.1f, 0.001f));
  REQUIRE(near(partial.events().front().energy_j, 144.0f, 0.5f));
  REQUIRE(partial.events().front().tissue_layer < bare_layer);
  REQUIRE(partial.events().front().tissue_layer == 1u);
}

TEST_CASE("combat_projectile: cover hides the lower body but not the upper body",
          "[combat_projectile]") {
  nd::World world = make_world(32, 32, 32);
  const nd::Body body = make_body();
  const nd::EntityId target_id = static_cast<nd::EntityId>(13u);

  auto fire_at_height = [&](float height) {
    combat::BallisticsSystem system(still_config());
    combat::BallisticTarget target = make_target(target_id, vec(10.0f, 10.0f, 5.0f), &body);
    target.cover = 0.6f; // открыт только пояс [5.18, 5.9] м
    system.add_target(target);
    system.spawn(make_shot(vec(0.0f, 10.0f, height), vec(1.0f, 0.0f, 0.0f), 200.0f));
    system.tick(world);
    return system.events().size();
  };

  REQUIRE(fire_at_height(4.5f) == 0u);
  REQUIRE(fire_at_height(5.75f) == 1u);
}

TEST_CASE("combat_projectile: a near miss suppresses the target and suppression decays",
          "[combat_projectile]") {
  nd::World world = make_world(32, 32, 32);
  const nd::EntityId target_id = static_cast<nd::EntityId>(17u);

  combat::BallisticsSystem system(still_config());
  system.add_target(make_target(target_id, vec(10.0f, 10.0f, 5.0f), nullptr));
  // Пуля идёт параллельно цели на 0.5 м в стороне: в силуэт (0.3 м) не
  // попадает, но проходит ближе suppression_radius_m (1.5 м).
  system.spawn(make_shot(vec(0.0f, 10.5f, 5.0f), vec(1.0f, 0.0f, 0.0f), 200.0f));
  system.tick(world);

  REQUIRE(system.events().empty());
  const float first = system.suppression(target_id);
  REQUIRE(first > 0.05f);
  REQUIRE(first <= 1.0f);
  REQUIRE(system.stats().suppression_events >= 1u);

  system.clear_projectiles();
  system.tick(world);
  const float second = system.suppression(target_id);
  REQUIRE(second > 0.0f);
  REQUIRE(second < first);

  for (int tick = 0; tick < 400; ++tick) {
    system.tick(world);
  }
  REQUIRE(system.suppression(target_id) == 0.0f);
}

TEST_CASE("combat_projectile: spawn/tick/reset cycles leave no state behind",
          "[combat_projectile]") {
  nd::World world = make_world(16, 16, 16);
  add_wall_plane_x(world, 6);
  const nd::Body body = make_body();

  combat::BallisticsSystem system(still_config(), 64);
  for (int cycle = 0; cycle < 300; ++cycle) {
    system.add_target(make_target(static_cast<nd::EntityId>(21u), vec(5.0f, 5.0f, 5.0f), &body));
    for (int shot = 0; shot < 32; ++shot) {
      system.spawn(make_shot(vec(1.0f, 5.0f, 5.0f),
                             vec(1.0f, 0.1f * static_cast<float>(shot), 0.0f), 300.0f));
    }
    run_until_empty(system, world, 8);
    REQUIRE(system.projectiles().empty());
    system.reset();
    REQUIRE(system.projectiles().empty());
    REQUIRE(system.events().empty());
    REQUIRE(system.targets().empty());
    REQUIRE(system.suppression(static_cast<nd::EntityId>(21u)) == 0.0f);
    REQUIRE(system.stats().active == 0u);
  }
}

TEST_CASE("combat_projectile: 200 rounds at 20 Hz fit the projectile budget",
          "[combat_projectile]") {
  constexpr std::uint32_t kRounds = 200;
  constexpr int kTargets = 8;
  constexpr int kWarmupTicks = 10;
  constexpr int kTicks = 200;

  // Закрытая комната 48 x 16 x 20 м (24 x 8 x 8 тайлов): рикошеты держат
  // снаряды в объёме, поэтому нагрузка на тик не падает.
  nd::World world = make_world(24, 8, 8);
  for (int y = 0; y < world.size.y; ++y) {
    for (int z = 0; z < world.size.z; ++z) {
      for (int x = 0; x < world.size.x; ++x) {
        const bool wall = x == 0 || x == world.size.x - 1 || y == 0 || y == world.size.y - 1 ||
                          z == 0 || z == world.size.z - 1;
        if (!wall) {
          continue;
        }
        nd::Tile& tile =
            world.at(nd::Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                               static_cast<std::int16_t>(z)});
        tile.type = combat::kTileTypeWall;
        tile.flags = static_cast<std::uint16_t>(tile.flags | combat::kTileFlagBlocking);
      }
    }
  }

  combat::BallisticsConfig config = still_config();
  config.restitution = 0.98f;
  config.max_ricochets = 64;
  config.max_range_m = 2000.0f;
  config.max_lifetime_s = 0.0f;

  combat::BallisticsSystem system(config, 512);
  for (int t = 0; t < kTargets; ++t) {
    combat::BallisticTarget target =
        make_target(static_cast<nd::EntityId>(static_cast<std::uint32_t>(100 + t)),
                    vec(10.0f + 2.0f * static_cast<float>(t), 8.0f, 10.0f), nullptr);
    target.half_extent = vec(0.3f, 0.3f, 0.8f);
    system.add_target(target);
  }

  std::uint64_t sequence = 1;
  auto refill = [&]() {
    while (system.projectiles().size() < kRounds) {
      const std::uint32_t k = static_cast<std::uint32_t>(sequence++);
      const float x = 2.0f + 2.0f * static_cast<float>(k % 20u);
      const float y = 3.0f + static_cast<float>(k % 5u);
      const float z = 3.0f + static_cast<float>(k % 7u);
      const float vy = (static_cast<float>(k % 7u) - 3.0f) * 0.02f;
      const float vz = (static_cast<float>(k % 5u) - 2.0f) * 0.02f;
      system.spawn(make_shot(vec(x, y, z), vec(1.0f, vy, vz), 300.0f));
    }
  };

  for (int tick = 0; tick < kWarmupTicks; ++tick) {
    refill();
    system.tick(world);
  }

  std::vector<double> samples;
  samples.reserve(kTicks);
  for (int tick = 0; tick < kTicks; ++tick) {
    refill();
    const Clock::time_point start = Clock::now();
    system.tick(world);
    samples.push_back(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
  }

  std::sort(samples.begin(), samples.end());
  const std::size_t rank = (samples.size() * 95 + 99) / 100; // ceil(0.95 * n)
  const double p95_ms = samples[rank - 1];
  std::printf("combat_projectile: 200 rounds at 20 Hz, p95 tick = %.3f ms\n", p95_ms);

#if defined(NDEBUG)
  constexpr double kP95BudgetMs = 4.0;
#else
  constexpr double kP95BudgetMs = 10.0; // Debug: без оптимизаций
#endif
  REQUIRE(p95_ms < kP95BudgetMs);

  // Тик мог снять часть снарядов (стена/цель), поэтому «в полёте 200»
  // проверяем после доспавна — сама нагрузка тика измерена выше.
  refill();
  REQUIRE(system.projectiles().size() == kRounds);
}
