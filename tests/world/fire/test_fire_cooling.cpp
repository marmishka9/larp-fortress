// tests/world/fire/test_fire_cooling.cpp — тесты задачи M47-FIRE-01.
//
// Зона: tests/world/fire/** (AGENTS.md §2). Покрытие:
//   * FireOptions::cooldown_dk_per_s (default 0) и max_hot_tiles (16384);
//     при cooldown 100 dk/s выгоревший тайл, потушенный тайл и прогретые
//     соседи возвращаются к kRoomTemperatureDk не позже 60 шагов 1 Гц;
//     при cooldown 0 тайл остаётся горячим (поведение M9/M46);
//   * список hot_ ограничен max_hot_tiles и не растёт при переполнении;
//     hot_tiles()/active_tiles() не считают мёртвые ячейки после douse() вне
//     шага; 0 в max_hot_tiles выключает остывание;
//   * пустой шаг (0 ячеек/мокрости/горячих/дыма) растит ticks() и не требует
//     сетки (ранний выход до ensure_grid).
//
// Детерминизм: сценарии используют flammability 0, поэтому броски Rng не
// влияют на результат; seed задан явно.

#include <cstdint>
#include <cstdio>

#include "contracts/world.hpp"
#include "fire_system.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr nd::DefId kWood = 10;
constexpr nd::DefId kWater = 1;
constexpr nd::DefId kSmoke = 1;

nd::MaterialFireProps make_props(float ignition_k, float fuel, float burn_rate, float heat_dk_per_s,
                                 float flammability) {
  nd::MaterialFireProps props;
  props.ignition_k = ignition_k;
  props.fuel = fuel;
  props.burn_rate = burn_rate;
  props.heat_dk_per_s = heat_dk_per_s;
  props.flammability = flammability;
  return props;
}

std::uint32_t count_events(const nd::FireSystem& fire, nd::FireEventKind kind) {
  std::uint32_t count = 0;
  for (const nd::FireEvent& event : fire.events()) {
    if (event.kind == kind) {
      ++count;
    }
  }
  return count;
}

} // namespace

TEST_CASE("world_fire: cooldown cools burned-out tile and warmed neighbour within 60 steps",
          "[world_fire]") {
  nd::World world;
  world.size = {6, 4, 3};

  nd::FireSystem fire;
  // Дефолты M47-FIRE-01: остывание выключено, предел списка 16384.
  REQUIRE(fire.options().cooldown_dk_per_s == 0.0f);
  REQUIRE(fire.options().max_hot_tiles == 16384u);

  fire.set_seed(101);
  fire.set_smoke_gas(kSmoke);
  fire.set_material(kWood, make_props(400.0f, 10.0f, 5.0f, 1500.0f, 0.0f));
  nd::FireOptions options = fire.options();
  options.cooldown_dk_per_s = 100.0f;
  fire.set_options(options);

  const nd::Vec3i source{2, 2, 1};
  const nd::Vec3i neighbour{3, 2, 1};
  world.at(source).material = kWood;

  REQUIRE(fire.ignite(world, source));
  fire.tick(world);
  REQUIRE(world.at(source).temperature_dk > nd::kRoomTemperatureDk);
  // Сосед прогрет теплопередачей, но не горит.
  REQUIRE(world.at(neighbour).temperature_dk > nd::kRoomTemperatureDk);
  REQUIRE_FALSE(fire.burning(neighbour));

  int steps_to_burnout = 0;
  while (fire.burning(source) && steps_to_burnout < 100) {
    fire.tick(world);
    ++steps_to_burnout;
  }
  REQUIRE_FALSE(fire.burning(source));
  REQUIRE(steps_to_burnout < 100);
  REQUIRE(count_events(fire, nd::FireEventKind::BurnedOut) == 1u);
  REQUIRE(world.at(source).temperature_dk > nd::kRoomTemperatureDk);

  int cooling_steps = 0;
  while ((world.at(source).temperature_dk != nd::kRoomTemperatureDk ||
          world.at(neighbour).temperature_dk != nd::kRoomTemperatureDk) &&
         cooling_steps < 60) {
    fire.tick(world);
    ++cooling_steps;
  }
  REQUIRE(cooling_steps <= 60);
  REQUIRE(world.at(source).temperature_dk == nd::kRoomTemperatureDk);
  REQUIRE(world.at(neighbour).temperature_dk == nd::kRoomTemperatureDk);
  REQUIRE(fire.hot_tiles() == 0u);
}

TEST_CASE("world_fire: extinguished tile cools to room within 60 steps", "[world_fire]") {
  nd::World world;
  world.size = {5, 4, 3};

  nd::FireSystem fire;
  fire.set_seed(102);
  fire.set_smoke_gas(kSmoke);
  fire.set_water_fluid(kWater);
  fire.set_material(kWood, make_props(400.0f, 1000.0f, 1.0f, 100.0f, 0.0f));
  nd::FireOptions options = fire.options();
  options.cooldown_dk_per_s = 100.0f;
  fire.set_options(options);

  const nd::Vec3i pos{2, 2, 1};
  nd::Tile& tile = world.at(pos);
  tile.material = kWood;
  tile.liquid = static_cast<std::uint8_t>(kWater);
  tile.liquid_level = 7;
  tile.temperature_dk = 5000;

  REQUIRE(fire.ignite(world, pos));
  fire.tick(world); // вода тушит и остужает на 1500 dk
  REQUIRE_FALSE(fire.burning(pos));
  REQUIRE(count_events(fire, nd::FireEventKind::Extinguished) == 1u);
  REQUIRE(tile.temperature_dk > nd::kRoomTemperatureDk);

  int cooling_steps = 0;
  while (tile.temperature_dk != nd::kRoomTemperatureDk && cooling_steps < 60) {
    fire.tick(world);
    ++cooling_steps;
  }
  REQUIRE(cooling_steps <= 60);
  REQUIRE(tile.temperature_dk == nd::kRoomTemperatureDk);
  REQUIRE(fire.hot_tiles() == 0u);
}

TEST_CASE("world_fire: cooldown zero keeps tiles hot", "[world_fire]") {
  nd::World world;
  world.size = {5, 4, 3};

  nd::FireSystem fire;
  fire.set_seed(103);
  fire.set_material(kWood, make_props(400.0f, 10.0f, 5.0f, 1500.0f, 0.0f));

  const nd::Vec3i source{2, 2, 1};
  world.at(source).material = kWood;
  REQUIRE(fire.ignite(world, source));
  for (int i = 0; i < 40 && fire.burning(source); ++i) {
    fire.tick(world);
  }
  REQUIRE_FALSE(fire.burning(source));
  const std::uint16_t after_burnout = world.at(source).temperature_dk;
  REQUIRE(after_burnout > nd::kRoomTemperatureDk);

  for (int i = 0; i < 100; ++i) {
    fire.tick(world);
  }
  // cooldown_dk_per_s == 0 — прежнее поведение: тайл остаётся горячим.
  REQUIRE(world.at(source).temperature_dk == after_burnout);
  REQUIRE(fire.hot_tiles() >= 1u);
}

TEST_CASE("world_fire: hot list respects max_hot_tiles and dead cells after douse",
          "[world_fire]") {
  nd::World world;
  world.size = {8, 4, 2};

  nd::FireSystem fire;
  fire.set_seed(104);
  fire.set_material(kWood, make_props(200.0f, 1000.0f, 1.0f, 100.0f, 0.0f));
  nd::FireOptions options = fire.options();
  options.cooldown_dk_per_s = 100.0f;
  options.damp_evaporation_per_tick = 0.0f;
  options.max_hot_tiles = 3;
  fire.set_options(options);

  // 5 тайлов выше комнаты через douse(): в hot_ попадают только первые 3.
  for (int x = 0; x < 5; ++x) {
    const nd::Vec3i pos{static_cast<std::int16_t>(x), 0, 0};
    world.at(pos).temperature_dk = 5000;
    REQUIRE(fire.douse(world, pos, 0.01f));
  }
  REQUIRE(fire.hot_tiles() == 3u);
  REQUIRE(fire.hot_tiles() <= options.max_hot_tiles);

  // douse() вне шага тушит горящий тайл и сразу убирает мёртвую ячейку:
  // active_tiles() и hot_tiles() её не считают.
  const nd::Vec3i burn{6, 2, 1};
  world.at(burn).material = kWood;
  world.at(burn).temperature_dk = 4500;
  REQUIRE(fire.ignite(world, burn));
  REQUIRE(fire.active_tiles() == 1u);
  REQUIRE(fire.douse(world, burn, 1.0f));
  REQUIRE_FALSE(fire.burning(burn));
  REQUIRE(fire.active_tiles() == 0u);
  REQUIRE(fire.hot_tiles() == 3u);

  // Зарегистрированные горячие тайлы остывают и уходят из списка.
  for (int i = 0; i < 25; ++i) {
    fire.tick(world);
  }
  REQUIRE(fire.hot_tiles() == 0u);
}

TEST_CASE("world_fire: max_hot_tiles zero disables cooling", "[world_fire]") {
  nd::World world;
  world.size = {4, 4, 2};

  nd::FireSystem fire;
  fire.set_seed(105);
  fire.set_material(kWood, make_props(200.0f, 1000.0f, 1.0f, 100.0f, 0.0f));
  nd::FireOptions options = fire.options();
  options.cooldown_dk_per_s = 100.0f;
  options.max_hot_tiles = 0;
  options.damp_evaporation_per_tick = 0.0f;
  fire.set_options(options);

  const nd::Vec3i pos{1, 1, 1};
  world.at(pos).temperature_dk = 5000;
  REQUIRE(fire.douse(world, pos, 0.01f));
  const std::uint16_t cooled_by_douse = world.at(pos).temperature_dk;
  REQUIRE(cooled_by_douse > nd::kRoomTemperatureDk);
  REQUIRE(fire.hot_tiles() == 0u);

  for (int i = 0; i < 50; ++i) {
    fire.tick(world);
  }
  // Список выключен: новые горячие тайлы не регистрируются и не остывают.
  REQUIRE(fire.hot_tiles() == 0u);
  REQUIRE(world.at(pos).temperature_dk == cooled_by_douse);
}

TEST_CASE("world_fire: empty step grows ticks and needs no grid", "[world_fire]") {
  nd::World world;
  world.size = {64, 64, 8};

  nd::FireSystem fire;
  fire.tick(world);
  fire.tick(world);
  REQUIRE(fire.ticks() == 2u);
  REQUIRE(fire.active_tiles() == 0u);
  REQUIRE(fire.damp_tiles() == 0u);
  REQUIRE(fire.hot_tiles() == 0u);
  REQUIRE(fire.tile_fuel_overrides() == 0u);
  REQUIRE(fire.events().empty());

  // Первый ignite() сам вызывает ensure_grid() и работает после пустых шагов.
  fire.set_material(kWood, make_props(200.0f, 100.0f, 1.0f, 100.0f, 0.0f));
  world.size = {4, 4, 2};
  const nd::Vec3i pos{1, 1, 1};
  world.at(pos).material = kWood;
  REQUIRE(fire.ignite(world, pos));
  REQUIRE(fire.burning(pos));
  REQUIRE(fire.active_tiles() == 1u);
  fire.tick(world);
  REQUIRE(fire.ticks() == 3u);
}
