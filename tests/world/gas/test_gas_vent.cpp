// tests/world/gas/test_gas_vent.cpp — тесты задачи M9-GAS-02.
//
// Зона: tests/world/gas/** (AGENTS.md §2). Покрытие:
//   * диффузия не проходит сквозь стену: газ остаётся по свою сторону;
//   * утечка внутри стены (труба) подаёт газ в проходимые соседние тайлы;
//   * утечка без единого проходимого приёмника не добавляет газ и не ломает
//     баланс массы;
//   * масса сходится точно при одновременной работе источника, утечки,
//     вентиляции и диффузии: injected - extracted - discarded == в мире;
//   * масса сохраняется при смене размера мира (старый газ списывается).

#include <cstdint>

#include "contracts/world.hpp"
#include "gas_system.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr nd::DefId kSmoke = 1;

nd::GasProps make_props(float diffusion) {
  nd::GasProps props;
  props.diffusion = diffusion;
  return props;
}

void block_tile(nd::World& world, nd::Vec3i pos) {
  world.at(pos).flags = static_cast<std::uint16_t>(world.at(pos).flags | nd::kGasTileFlagBlocking);
}

} // namespace

TEST_CASE("world_gas: diffusion does not cross a solid wall", "[world_gas]") {
  nd::World world;
  world.size = {6, 1, 1};
  block_tile(world, {3, 0, 0});

  nd::GasSystem gas;
  REQUIRE(gas.set_gas(kSmoke, make_props(0.5f)));
  REQUIRE(gas.emit(world, {1, 0, 0}, kSmoke, 200));
  REQUIRE(gas.total_concentration() == 200u);

  for (int tick = 0; tick < 40; ++tick) {
    gas.tick(world);
  }

  // Газ разошёлся влево, но стена на x=3 его не пропустила.
  REQUIRE(gas.concentration({0, 0, 0}, kSmoke) > 0u);
  REQUIRE(gas.concentration({2, 0, 0}, kSmoke) > 0u);
  REQUIRE(gas.concentration({3, 0, 0}, kSmoke) == 0u);
  REQUIRE(gas.concentration({4, 0, 0}, kSmoke) == 0u);
  REQUIRE(gas.concentration({5, 0, 0}, kSmoke) == 0u);
  REQUIRE(gas.total_concentration() == 200u);
  REQUIRE(gas.mass_error() == 0);
}

TEST_CASE("world_gas: a leak inside a wall feeds passable neighbours", "[world_gas]") {
  nd::World world;
  world.size = {5, 5, 1};
  block_tile(world, {2, 2, 0}); // труба/камень: сам тайл непроницаем

  nd::GasSystem gas;
  REQUIRE(gas.set_gas(kSmoke, make_props(0.0f))); // без диффузии: считаем приток
  REQUIRE(gas.add_leak({2, 2, 0}, kSmoke, 24));
  REQUIRE(gas.leak_count() == 1u);
  REQUIRE_FALSE(gas.emit(world, {2, 2, 0}, kSmoke, 10)); // в стену напрямую нельзя

  gas.tick(world);

  // 24 единицы делятся между 4 проходимыми соседями в плоскости z=0.
  REQUIRE(gas.concentration({1, 2, 0}, kSmoke) == 6u);
  REQUIRE(gas.concentration({3, 2, 0}, kSmoke) == 6u);
  REQUIRE(gas.concentration({2, 1, 0}, kSmoke) == 6u);
  REQUIRE(gas.concentration({2, 3, 0}, kSmoke) == 6u);
  REQUIRE(gas.concentration({2, 2, 0}, kSmoke) == 0u); // стена газ не держит
  REQUIRE(gas.leaked_units() == 24u);
  REQUIRE(gas.injected_units() == 24u);
  REQUIRE(gas.total_concentration() == 24u);
  REQUIRE(gas.mass_error() == 0);

  // Утечка снимается.
  REQUIRE(gas.clear_leaks({2, 2, 0}) == 1u);
  REQUIRE(gas.leak_count() == 0u);
  REQUIRE(gas.clear_leaks({2, 2, 0}) == 0u);
}

TEST_CASE("world_gas: a leak with no passable receivers injects nothing", "[world_gas]") {
  nd::World world;
  world.size = {3, 3, 1};
  block_tile(world, {1, 1, 0});
  block_tile(world, {0, 1, 0});
  block_tile(world, {2, 1, 0});
  block_tile(world, {1, 0, 0});
  block_tile(world, {1, 2, 0});

  nd::GasSystem gas;
  REQUIRE(gas.set_gas(kSmoke, make_props(0.0f)));
  REQUIRE(gas.add_leak({1, 1, 0}, kSmoke, 10, 2));
  REQUIRE(gas.leak_count() == 1u);

  gas.tick(world);
  gas.tick(world);

  REQUIRE(gas.total_concentration() == 0u);
  REQUIRE(gas.injected_units() == 0u);
  REQUIRE(gas.leaked_units() == 0u);
  REQUIRE(gas.leak_count() == 0u); // исчерпалась по счётчику шагов
  REQUIRE(gas.mass_error() == 0);
}

TEST_CASE("world_gas: mass stays balanced with sources, leaks, vents and diffusion",
          "[world_gas]") {
  nd::World world;
  world.size = {8, 8, 1};

  nd::GasSystem gas;
  REQUIRE(gas.set_gas(kSmoke, make_props(0.25f)));
  REQUIRE(gas.emit(world, {4, 4, 0}, kSmoke, 100));
  REQUIRE(gas.add_source({1, 1, 0}, kSmoke, 5));
  REQUIRE(gas.add_leak({7, 7, 0}, kSmoke, 7));
  REQUIRE(gas.set_vent({2, 2, 0}, 9));

  for (int tick = 0; tick < 60; ++tick) {
    gas.tick(world);
    // Целочисленная модель: баланс сходится точно на каждом шаге.
    REQUIRE(gas.mass_error() == 0);
  }

  REQUIRE(gas.injected_units() > 100u);
  REQUIRE(gas.leaked_units() > 0u);
  REQUIRE(gas.extracted_units() > 0u);
  REQUIRE(gas.total_concentration() == gas.injected_units() - gas.extracted_units());
  REQUIRE(gas.discarded_units() == 0u);
}

TEST_CASE("world_gas: resizing the world discards its gas and keeps the balance", "[world_gas]") {
  nd::World world;
  world.size = {6, 6, 1};

  nd::GasSystem gas;
  REQUIRE(gas.set_gas(kSmoke, make_props(0.25f)));
  REQUIRE(gas.emit(world, {3, 3, 0}, kSmoke, 120));
  for (int tick = 0; tick < 5; ++tick) {
    gas.tick(world);
  }
  const std::uint64_t before = gas.total_concentration();
  REQUIRE(before == 120u);

  world.size = {3, 3, 1};
  gas.tick(world);

  REQUIRE(gas.total_concentration() == 0u);
  REQUIRE(gas.discarded_units() == before);
  REQUIRE(gas.mass_error() == 0);
}
