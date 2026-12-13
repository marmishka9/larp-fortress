// tests/world/pressure/test_pressure_flow.cpp — тесты задачи M9-PRESSURE-02.
//
// Зона: tests/world/pressure/** (AGENTS.md §2). Покрытие расширения давления:
//   * выравнивание пары тайлов через equalize(): половина разницы, объём
//     сохраняется, уровень/давление никогда не отрицательны;
//   * пробоина (breach) открывает стены бокса, будит окрестность, создаёт поток
//     и точное сохранение объёма; оставшаяся стена держит жидкость;
//   * дверь ограничивает пропускную способность (door_units) и в тике, и в
//     equalize(); door_units = 0 — герметичная дверь, жидкость не проходит;
//   * утечка (leak) убирает объём и не оставляет отрицательных уровней;
//   * затопление (wet_tiles) растёт после пробоины;
//   * инварианты после «дёрганого» сценария: 0 <= level <= 7, 0 <= pressure <= 7,
//     active => мокрый тайл, liquid == 0 => level == 0.
//
// Бюджет 40k тайлов проверяется в test_pressure.cpp (M9-PRESSURE-01): там же
// остаются базовые тесты гравитации, смешивания жидкостей, диагоналей и сна.

#include <cstdint>

#include "contracts/world.hpp"
#include "pressure_system.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr nd::DefId kWater = 1;
constexpr nd::DefId kOil = 2;

nd::Vec3i v(int x, int y, int z) {
  return nd::Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                   static_cast<std::int16_t>(z)};
}

void set_wall(nd::World& world, nd::Vec3i p) {
  nd::Tile& tile = world.at(p);
  tile.type = nd::kPressureTileTypeWall;
  tile.flags = nd::kPressureTileFlagBlocking;
  tile.liquid = 0;
  tile.liquid_level = 0;
}

void set_open(nd::World& world, nd::Vec3i p) {
  nd::Tile& tile = world.at(p);
  tile.type = 0;
  tile.flags = 0;
  tile.liquid = 0;
  tile.liquid_level = 0;
}

// Дверь только флагом — проверяет вторую половину правила is_door().
void set_door_flag(nd::World& world, nd::Vec3i p) {
  set_open(world, p);
  world.at(p).flags = nd::kPressureTileFlagDoor;
}

void wall_floor(nd::World& world, int z) {
  for (int y = 0; y < world.size.y; ++y) {
    for (int x = 0; x < world.size.x; ++x) {
      set_wall(world, v(x, y, z));
    }
  }
}

int level_at(const nd::World& world, nd::Vec3i p) {
  return static_cast<int>(world.at(p).liquid_level);
}

std::uint8_t fluid_at(const nd::World& world, nd::Vec3i p) {
  return world.at(p).liquid;
}

int total_units(const nd::World& world) {
  int total = 0;
  for (int z = 0; z < world.size.z; ++z) {
    for (int y = 0; y < world.size.y; ++y) {
      for (int x = 0; x < world.size.x; ++x) {
        total += static_cast<int>(world.at(v(x, y, z)).liquid_level);
      }
    }
  }
  return total;
}

int units_beyond_x(const nd::World& world, int from_x) {
  int total = 0;
  for (int z = 0; z < world.size.z; ++z) {
    for (int y = 0; y < world.size.y; ++y) {
      for (int x = from_x; x < world.size.x; ++x) {
        total += static_cast<int>(world.at(v(x, y, z)).liquid_level);
      }
    }
  }
  return total;
}

// Инварианты задачи: уровень 0..7, давление 0..7, active => мокрый тайл,
// liquid == 0 => level == 0, level_at()/pressure_at() не отрицательны.
void require_invariants(const nd::World& world, const nd::PressureSystem& pressure) {
  for (int z = 0; z < world.size.z; ++z) {
    for (int y = 0; y < world.size.y; ++y) {
      for (int x = 0; x < world.size.x; ++x) {
        const nd::Vec3i p = v(x, y, z);
        const nd::Tile& tile = world.at(p);
        REQUIRE(tile.liquid_level <= nd::kLiquidMaxLevel);
        REQUIRE(pressure.level_at(world, p) >= 0);
        REQUIRE(pressure.pressure_at(world, p) >= 0);
        REQUIRE(pressure.pressure_at(world, p) <= nd::kLiquidMaxLevel);
        if (tile.liquid == 0) {
          REQUIRE(tile.liquid_level == 0);
        }
        if (pressure.active(p)) {
          REQUIRE(tile.liquid_level > 0);
        }
      }
    }
  }
}

} // namespace

TEST_CASE("world_pressure: equalize balances a pair and conserves volume", "[world_pressure]") {
  nd::World world;
  world.size = {4, 1, 3};
  wall_floor(world, 0);
  for (int x = 0; x < 4; ++x) {
    set_wall(world, v(x, 0, 2)); // потолок: паре некуда уходить вверх
  }

  nd::PressureSystem pressure;
  REQUIRE(pressure.fill(world, v(1, 0, 1), kWater, nd::kLiquidMaxLevel));

  // Половина разницы: 7 -> 4/3.
  REQUIRE(pressure.equalize(world, v(1, 0, 1), v(2, 0, 1)) == 3);
  REQUIRE(level_at(world, v(1, 0, 1)) == 4);
  REQUIRE(level_at(world, v(2, 0, 1)) == 3);
  REQUIRE(total_units(world) == nd::kLiquidMaxLevel);

  // Дальше разница 1 — «поровну» в 8-уровневом кванте, переноса нет.
  REQUIRE(pressure.equalize(world, v(1, 0, 1), v(2, 0, 1)) == 0);

  // max_units ограничивает перенос: 7 против 3 — это 2 единицы, не больше.
  REQUIRE(pressure.fill(world, v(1, 0, 1), kWater, nd::kLiquidMaxLevel));
  REQUIRE(pressure.equalize(world, v(1, 0, 1), v(2, 0, 1), 2) == 2);
  REQUIRE(level_at(world, v(1, 0, 1)) == 5);
  REQUIRE(level_at(world, v(2, 0, 1)) == 5);
  REQUIRE(total_units(world) == nd::kLiquidMaxLevel + 3);

  // Тот же тайл не выравнивается сам с собой, вне сетки — тоже 0.
  REQUIRE(pressure.equalize(world, v(1, 0, 1), v(1, 0, 1)) == 0);
  REQUIRE(pressure.equalize(world, v(1, 0, 1), v(9, 0, 1)) == 0);
  require_invariants(world, pressure);
}

TEST_CASE("world_pressure: equalize refuses walls and different fluids", "[world_pressure]") {
  {
    nd::World world;
    world.size = {4, 1, 2};
    wall_floor(world, 0);
    set_wall(world, v(2, 0, 1));
    nd::PressureSystem pressure;
    REQUIRE(pressure.fill(world, v(1, 0, 1), kWater, nd::kLiquidMaxLevel));
    REQUIRE(pressure.equalize(world, v(1, 0, 1), v(2, 0, 1)) == 0); // стена
    REQUIRE(level_at(world, v(2, 0, 1)) == 0);
    REQUIRE(total_units(world) == nd::kLiquidMaxLevel);
  }

  {
    nd::World world;
    world.size = {4, 1, 2};
    wall_floor(world, 0);
    nd::PressureSystem pressure;
    REQUIRE(pressure.fill(world, v(1, 0, 1), kWater, nd::kLiquidMaxLevel));
    REQUIRE(pressure.fill(world, v(2, 0, 1), kOil, 2));
    REQUIRE(pressure.equalize(world, v(1, 0, 1), v(2, 0, 1)) == 0); // нефть не вытесняется
    REQUIRE(fluid_at(world, v(2, 0, 1)) == kOil);
    REQUIRE(level_at(world, v(2, 0, 1)) == 2);
    REQUIRE(total_units(world) == nd::kLiquidMaxLevel + 2);
  }
}

TEST_CASE("world_pressure: door caps equalize and can be sealed", "[world_pressure]") {
  const auto build = [](nd::World& world) {
    world.size = {4, 1, 2};
    wall_floor(world, 0);
    set_door_flag(world, v(2, 0, 1)); // дверь флагом
  };

  {
    nd::World world;
    build(world);
    nd::PressureSystem pressure; // door_units по умолчанию = 1
    REQUIRE(pressure.fill(world, v(1, 0, 1), kWater, nd::kLiquidMaxLevel));
    REQUIRE(pressure.equalize(world, v(1, 0, 1), v(2, 0, 1)) == 1);
    REQUIRE(level_at(world, v(2, 0, 1)) == 1);
    REQUIRE(total_units(world) == nd::kLiquidMaxLevel);
  }

  {
    nd::World world;
    build(world);
    nd::PressureOptions options;
    options.door_units = 0; // герметичная дверь
    nd::PressureSystem pressure;
    pressure.set_options(options);
    REQUIRE(pressure.fill(world, v(1, 0, 1), kWater, nd::kLiquidMaxLevel));
    REQUIRE(pressure.equalize(world, v(1, 0, 1), v(2, 0, 1)) == 0);
    REQUIRE(level_at(world, v(2, 0, 1)) == 0);
    REQUIRE(total_units(world) == nd::kLiquidMaxLevel);
  }
}

TEST_CASE("world_pressure: door caps one transfer per tick", "[world_pressure]") {
  // x=0..1 — полный бак, x=2 — дверь, x=3 — стена. Единственная пара с
  // разницей давлений — (1,2), поэтому units_moved за один тик равен ровно
  // пропускной способности двери.
  const auto build = [](nd::World& world, bool door_by_type) {
    world.size = {4, 1, 3};
    wall_floor(world, 0);
    for (int x = 0; x < 4; ++x) {
      set_wall(world, v(x, 0, 2)); // потолок
    }
    set_wall(world, v(3, 0, 1));
    if (door_by_type) {
      world.at(v(2, 0, 1)).type = nd::kPressureTileTypeDoor;
    } else {
      set_door_flag(world, v(2, 0, 1));
    }
  };

  {
    nd::World world;
    build(world, true);
    nd::PressureOptions options;
    options.sleep_idle_steps = 0;
    nd::PressureSystem pressure;
    pressure.set_options(options);
    REQUIRE(pressure.fill(world, v(0, 0, 1), kWater, nd::kLiquidMaxLevel));
    REQUIRE(pressure.fill(world, v(1, 0, 1), kWater, nd::kLiquidMaxLevel));
    pressure.tick(world);
    REQUIRE(pressure.stats().units_moved == 1u); // door_units по умолчанию = 1
    REQUIRE(pressure.stats().door_transfers == 1u);
    REQUIRE(level_at(world, v(2, 0, 1)) == 1);
    REQUIRE(total_units(world) == nd::kLiquidMaxLevel * 2);
  }

  {
    nd::World world;
    build(world, false);
    nd::PressureOptions options;
    options.sleep_idle_steps = 0;
    options.door_units = 3;
    nd::PressureSystem pressure;
    pressure.set_options(options);
    REQUIRE(pressure.fill(world, v(0, 0, 1), kWater, nd::kLiquidMaxLevel));
    REQUIRE(pressure.fill(world, v(1, 0, 1), kWater, nd::kLiquidMaxLevel));
    pressure.tick(world);
    REQUIRE(pressure.stats().units_moved == 3u);
    REQUIRE(level_at(world, v(2, 0, 1)) == 3);
  }

  {
    nd::World world;
    build(world, false);
    nd::PressureOptions options;
    options.sleep_idle_steps = 0;
    options.door_units = 0; // герметично: поток не идёт вовсе
    nd::PressureSystem pressure;
    pressure.set_options(options);
    REQUIRE(pressure.fill(world, v(0, 0, 1), kWater, nd::kLiquidMaxLevel));
    REQUIRE(pressure.fill(world, v(1, 0, 1), kWater, nd::kLiquidMaxLevel));
    for (int tick = 0; tick < 40; ++tick) {
      pressure.tick(world);
    }
    REQUIRE(pressure.stats().units_moved == 0u);
    REQUIRE(pressure.stats().door_transfers == 0u);
    REQUIRE(level_at(world, v(2, 0, 1)) == 0);
    REQUIRE(level_at(world, v(3, 0, 1)) == 0);
    REQUIRE(total_units(world) == nd::kLiquidMaxLevel * 2);
    require_invariants(world, pressure);
  }
}

TEST_CASE("world_pressure: door slows the flow compared to an open passage", "[world_pressure]") {
  // Одинаковая геометрия: бак x=0..1 полный, проход x=2, комната x=3..5.
  // За один тик через открытый проход уходит delta/2 (3 единицы), через
  // дверь — не больше door_units (1).
  const auto build = [](nd::World& world, bool door) {
    world.size = {6, 1, 3};
    wall_floor(world, 0);
    for (int x = 0; x < 6; ++x) {
      set_wall(world, v(x, 0, 2));
    }
    if (door) {
      set_door_flag(world, v(2, 0, 1));
    }
  };

  int open_passage = 0;
  int door_passage = 0;
  int open_total = 0;
  int door_total = 0;
  {
    nd::World world;
    build(world, false);
    nd::PressureOptions options;
    options.sleep_idle_steps = 0;
    nd::PressureSystem pressure;
    pressure.set_options(options);
    REQUIRE(pressure.fill(world, v(0, 0, 1), kWater, nd::kLiquidMaxLevel));
    REQUIRE(pressure.fill(world, v(1, 0, 1), kWater, nd::kLiquidMaxLevel));
    pressure.tick(world);
    open_passage = level_at(world, v(2, 0, 1));
    open_total = total_units(world);
    require_invariants(world, pressure);
  }
  {
    nd::World world;
    build(world, true);
    nd::PressureOptions options;
    options.sleep_idle_steps = 0;
    nd::PressureSystem pressure;
    pressure.set_options(options);
    REQUIRE(pressure.fill(world, v(0, 0, 1), kWater, nd::kLiquidMaxLevel));
    REQUIRE(pressure.fill(world, v(1, 0, 1), kWater, nd::kLiquidMaxLevel));
    pressure.tick(world);
    door_passage = level_at(world, v(2, 0, 1));
    door_total = total_units(world);
    require_invariants(world, pressure);
  }

  REQUIRE(open_passage == 3); // половина разницы 7 против 0
  REQUIRE(door_passage == 1); // пропускная способность двери
  REQUIRE(door_passage < open_passage);
  // Объём в обоих мирах одинаков — дверь только замедляет, а не теряет.
  REQUIRE(open_total == nd::kLiquidMaxLevel * 2);
  REQUIRE(door_total == nd::kLiquidMaxLevel * 2);
}

TEST_CASE("world_pressure: breach opens walls, floods the room and keeps volume",
          "[world_pressure]") {
  nd::World world;
  world.size = {12, 6, 5};
  wall_floor(world, 0);

  // Разделительная стена x=4 на z=1..4.
  for (int z = 1; z <= 4; ++z) {
    for (int y = 0; y < 6; ++y) {
      set_wall(world, v(4, y, z));
    }
  }

  nd::PressureSystem pressure;
  constexpr int kPoolTiles = 6 * 3; // x=1..3, y=0..5
  for (int y = 0; y < 6; ++y) {
    for (int x = 1; x <= 3; ++x) {
      REQUIRE(pressure.fill(world, v(x, y, 1), kWater, nd::kLiquidMaxLevel));
    }
  }
  const int pool_units = kPoolTiles * nd::kLiquidMaxLevel;

  for (int tick = 0; tick < 30; ++tick) {
    pressure.tick(world);
  }
  REQUIRE(total_units(world) == pool_units);
  REQUIRE(units_beyond_x(world, 5) == 0); // комната за стеной сухая
  const std::uint32_t wet_before = pressure.wet_tiles(world);
  REQUIRE(wet_before > 0u);

  // Пробоина 1x2x2 в стене: y=2..3, z=1..2.
  const std::uint32_t opened = pressure.breach(world, v(4, 2, 1), v(4, 3, 2));
  REQUIRE(opened == 4u);
  REQUIRE(pressure.stats().breaches == 4u);
  REQUIRE(world.at(v(4, 2, 1)).type == 0);
  REQUIRE(world.at(v(4, 3, 2)).flags == 0);

  // Пробоина по открытым тайлам ничего не открывает и не считается.
  REQUIRE(pressure.breach(world, v(4, 2, 1), v(4, 3, 2)) == 0u);
  REQUIRE(pressure.stats().breaches == 4u);

  for (int tick = 0; tick < 800; ++tick) {
    pressure.tick(world);
  }

  REQUIRE(total_units(world) == pool_units);       // объём сохранён точно
  REQUIRE(pressure.wet_tiles(world) > wet_before); // затопление выросло
  bool room_wet = false;
  for (int y = 0; y < 6 && !room_wet; ++y) {
    for (int x = 5; x < 12; ++x) {
      if (fluid_at(world, v(x, y, 1)) == kWater && level_at(world, v(x, y, 1)) > 0) {
        room_wet = true;
        break;
      }
    }
  }
  REQUIRE(room_wet);

  // Оставшаяся часть стены держит жидкость.
  REQUIRE(world.at(v(4, 5, 3)).type == nd::kPressureTileTypeWall);
  REQUIRE(level_at(world, v(4, 5, 3)) == 0);
  require_invariants(world, pressure);
}

TEST_CASE("world_pressure: leak removes volume without going negative", "[world_pressure]") {
  nd::World world;
  world.size = {4, 1, 2};
  wall_floor(world, 0);

  nd::PressureSystem pressure;
  REQUIRE(pressure.fill(world, v(1, 0, 1), kWater, 5));
  REQUIRE(pressure.leak(world, v(1, 0, 1), 2) == 2);
  REQUIRE(level_at(world, v(1, 0, 1)) == 3);

  // Утечка больше уровня забирает только то, что есть.
  REQUIRE(pressure.leak(world, v(1, 0, 1), 100) == 3);
  REQUIRE(level_at(world, v(1, 0, 1)) == 0);
  REQUIRE(fluid_at(world, v(1, 0, 1)) == 0);
  REQUIRE(pressure.leak(world, v(1, 0, 1), 4) == 0); // сухо: забирать нечего
  REQUIRE(pressure.stats().leaked_units == 5u);
  REQUIRE(pressure.stats().drains == 1u);

  // Вне сетки и с неположительным объёмом — 0, без побочных эффектов.
  REQUIRE(pressure.leak(world, v(9, 0, 1), 3) == 0);
  REQUIRE(pressure.fill(world, v(2, 0, 1), kWater, 4));
  REQUIRE(pressure.leak(world, v(2, 0, 1), 0) == 0);
  REQUIRE(pressure.leak(world, v(2, 0, 1), -5) == 0);
  REQUIRE(level_at(world, v(2, 0, 1)) == 4);
  require_invariants(world, pressure);
}

TEST_CASE("world_pressure: levels and pressure stay non-negative under churn", "[world_pressure]") {
  nd::World world;
  world.size = {8, 6, 4};
  wall_floor(world, 0);
  // Детерминированная «рваная» геометрия: часть тайлов второго слоя — стены.
  for (int y = 0; y < 6; ++y) {
    for (int x = 0; x < 8; ++x) {
      if (((x * 5 + y * 3) % 7) == 0) {
        set_wall(world, v(x, y, 1));
      }
    }
  }

  nd::PressureOptions options;
  options.sleep_idle_steps = 2;
  nd::PressureSystem pressure;
  pressure.set_options(options);

  for (int step = 0; step < 40; ++step) {
    const int x = (step * 3) % 8;
    const int y = (step * 5) % 6;
    if (world.at(v(x, y, 1)).type != nd::kPressureTileTypeWall) {
      // Уровень всегда 1..7: fill(0) — это стирание тайла, а не «пустая вода».
      REQUIRE(pressure.fill(world, v(x, y, 1), step % 3 == 0 ? kOil : kWater, step % 7 + 1));
    }
    pressure.tick(world);
    if (step % 5 == 0) {
      (void)pressure.leak(world, v((step + 1) % 8, (step + 2) % 6, 1), step % 4);
    }
    if (step % 7 == 0) {
      // Пробиваем одиночную стену: открытие будит окрестность.
      const nd::Vec3i hole = v((step * 2) % 8, (step * 3) % 6, 1);
      (void)pressure.breach(world, hole, hole);
    }
    if (step % 8 == 0) {
      pressure.update(world, 0.25f); // аккумулятор и несколько шагов подряд
    }
    require_invariants(world, pressure);
  }
}
