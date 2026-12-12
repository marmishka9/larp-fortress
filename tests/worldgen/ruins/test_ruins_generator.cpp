// tests/worldgen/ruins/test_ruins_generator.cpp — тесты задачи M9-RUINS-01.
//
// Зона: tests/worldgen/ruins/** (AGENTS.md §2). Покрытие:
//   * детерминизм: один seed -> одинаковые тайлы и layout, другой seed -> отличия;
//   * руины строго ниже surface_z, поверхность остаётся травой/почвой;
//   * комнаты соединены (BFS по проходимым тайлам), висячих комнат нет;
//   * двери и лестницы проходимы и существуют;
//   * лут-контейнеры, узлы питания и точки спавна размещены;
//   * 32^3 и 64^3 генерируются быстрее 200 мс;
//   * выход за границы мира невозможен, размер мира не меняется.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/world.hpp"
#include "contracts/worldgen.hpp"
#include "ruins_generator.hpp"
#include "site_generator.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::SiteParams make_params(int sx, int sy, int sz, std::uint64_t seed, std::int16_t surface_z) {
  nd::SiteParams params;
  params.size = {static_cast<std::int16_t>(sx), static_cast<std::int16_t>(sy),
                 static_cast<std::int16_t>(sz)};
  params.seed = seed;
  params.surface_z = surface_z;
  return params;
}

struct Generated {
  nd::World world;
  nd::RuinsLayout layout;
};

Generated generate(const nd::SiteParams& params) {
  Generated result;
  nd::generate_site(result.world, params);
  result.layout = nd::generate_ruins(result.world, params);
  return result;
}

bool same_size(const nd::World& a, const nd::World& b) {
  return a.size.x == b.size.x && a.size.y == b.size.y && a.size.z == b.size.z;
}

bool tiles_equal(const nd::World& a, const nd::World& b) {
  if (!same_size(a, b)) {
    return false;
  }
  for (int z = 0; z < a.size.z; ++z) {
    for (int y = 0; y < a.size.y; ++y) {
      for (int x = 0; x < a.size.x; ++x) {
        const nd::Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                          static_cast<std::int16_t>(z)};
        const nd::Tile& ta = a.at(p);
        const nd::Tile& tb = b.at(p);
        if (ta.type != tb.type || ta.light != tb.light || ta.material != tb.material ||
            ta.liquid != tb.liquid) {
          return false;
        }
      }
    }
  }
  return true;
}

bool vec_equal(nd::Vec3i a, nd::Vec3i b) {
  return a.x == b.x && a.y == b.y && a.z == b.z;
}

bool vecs_equal(const std::vector<nd::Vec3i>& a, const std::vector<nd::Vec3i>& b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (!vec_equal(a[i], b[i])) {
      return false;
    }
  }
  return true;
}

bool layouts_equal(const nd::RuinsLayout& a, const nd::RuinsLayout& b) {
  if (a.rooms.size() != b.rooms.size() || a.corridors.size() != b.corridors.size()) {
    return false;
  }
  if (!vecs_equal(a.doors, b.doors) || !vecs_equal(a.stairs, b.stairs) ||
      !vecs_equal(a.loot, b.loot) || !vecs_equal(a.power_nodes, b.power_nodes) ||
      !vecs_equal(a.spawn_points, b.spawn_points)) {
    return false;
  }
  for (std::size_t i = 0; i < a.rooms.size(); ++i) {
    if (!vec_equal(a.rooms[i].min, b.rooms[i].min) || !vec_equal(a.rooms[i].max, b.rooms[i].max) ||
        a.rooms[i].floor_z != b.rooms[i].floor_z) {
      return false;
    }
  }
  return true;
}

std::size_t index_of(const nd::World& world, nd::Vec3i p) {
  const std::size_t x = static_cast<std::size_t>(p.x);
  const std::size_t y = static_cast<std::size_t>(p.y);
  const std::size_t z = static_cast<std::size_t>(p.z);
  return (z * static_cast<std::size_t>(world.size.y) + y) * static_cast<std::size_t>(world.size.x) +
         x;
}

// BFS по проходимым тайлам руин (6-связность) от центра первой комнаты.
std::vector<std::uint8_t> reachable_map(const nd::World& world, nd::Vec3i start) {
  const std::size_t sx = static_cast<std::size_t>(world.size.x);
  const std::size_t sy = static_cast<std::size_t>(world.size.y);
  const std::size_t sz = static_cast<std::size_t>(world.size.z);
  std::vector<std::uint8_t> visited(sx * sy * sz, 0);
  if (!world.in_bounds(start) || !nd::ruins_type_is_passable(world.at(start).type)) {
    return visited;
  }

  std::deque<nd::Vec3i> queue;
  queue.push_back(start);
  visited[index_of(world, start)] = 1;

  const int dx[6] = {1, -1, 0, 0, 0, 0};
  const int dy[6] = {0, 0, 1, -1, 0, 0};
  const int dz[6] = {0, 0, 0, 0, 1, -1};

  while (!queue.empty()) {
    const nd::Vec3i p = queue.front();
    queue.pop_front();
    for (int d = 0; d < 6; ++d) {
      const nd::Vec3i n{static_cast<std::int16_t>(p.x + dx[d]),
                        static_cast<std::int16_t>(p.y + dy[d]),
                        static_cast<std::int16_t>(p.z + dz[d])};
      if (!world.in_bounds(n)) {
        continue;
      }
      const std::size_t idx = index_of(world, n);
      if (visited[idx] != 0) {
        continue;
      }
      if (!nd::ruins_type_is_passable(world.at(n).type)) {
        continue;
      }
      visited[idx] = 1;
      queue.push_back(n);
    }
  }
  return visited;
}

bool reachable(const std::vector<std::uint8_t>& visited, const nd::World& world, nd::Vec3i p) {
  if (!world.in_bounds(p)) {
    return false;
  }
  return visited[index_of(world, p)] != 0;
}

} // namespace

TEST_CASE("worldgen_ruins: same seed is deterministic, different seed differs",
          "[worldgen_ruins]") {
  const nd::SiteParams params = make_params(32, 32, 32, 123456, 24);

  const Generated first = generate(params);
  const Generated second = generate(params);

  REQUIRE(first.layout.generated);
  REQUIRE(same_size(first.world, second.world));
  REQUIRE(tiles_equal(first.world, second.world));
  REQUIRE(layouts_equal(first.layout, second.layout));

  nd::SiteParams other_params = params;
  other_params.seed = params.seed + 1;
  const Generated other = generate(other_params);

  REQUIRE(other.layout.generated);
  REQUIRE_FALSE(
      (tiles_equal(first.world, other.world) && layouts_equal(first.layout, other.layout)));
}

TEST_CASE("worldgen_ruins: ruins stay below the surface and leave it intact", "[worldgen_ruins]") {
  const nd::SiteParams params = make_params(32, 32, 32, 777, 24);
  const Generated result = generate(params);
  const int surface = static_cast<int>(nd::site_surface_z(params));

  REQUIRE(result.layout.generated);
  REQUIRE_FALSE(result.layout.rooms.empty());

  int ruin_tiles = 0;
  for (int z = 0; z < result.world.size.z; ++z) {
    for (int y = 0; y < result.world.size.y; ++y) {
      for (int x = 0; x < result.world.size.x; ++x) {
        const nd::Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                          static_cast<std::int16_t>(z)};
        const std::uint8_t type = result.world.at(p).type;
        if (nd::ruins_type_is_ruin(type)) {
          ++ruin_tiles;
          REQUIRE(z < surface);
        }
      }
    }
  }
  REQUIRE(ruin_tiles > 0);

  // Поверхность осталась травой/почвой — руины её не пробили.
  for (int y = 0; y < result.world.size.y; ++y) {
    for (int x = 0; x < result.world.size.x; ++x) {
      const nd::Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                        static_cast<std::int16_t>(surface)};
      const nd::SiteTile type = static_cast<nd::SiteTile>(result.world.at(p).type);
      REQUIRE((type == nd::SiteTile::Grass || type == nd::SiteTile::Soil));
    }
  }
}

TEST_CASE("worldgen_ruins: rooms are connected and none dangles", "[worldgen_ruins]") {
  const nd::SiteParams params = make_params(32, 32, 32, 4242, 24);
  const Generated result = generate(params);

  REQUIRE(result.layout.generated);
  REQUIRE(result.layout.rooms.size() >= 2);

  const nd::Vec3i start = result.layout.rooms.front().center;
  REQUIRE(nd::ruins_type_is_passable(result.world.at(start).type));
  const std::vector<std::uint8_t> visited = reachable_map(result.world, start);

  for (const nd::RuinsRoom& room : result.layout.rooms) {
    REQUIRE(nd::ruins_type_is_passable(result.world.at(room.center).type));
    REQUIRE(reachable(visited, result.world, room.center));
  }
}

TEST_CASE("worldgen_ruins: doors and stairs are passable", "[worldgen_ruins]") {
  const nd::SiteParams params = make_params(32, 32, 32, 9001, 24);
  const Generated result = generate(params);

  REQUIRE(result.layout.generated);
  REQUIRE_FALSE(result.layout.doors.empty());
  REQUIRE_FALSE(result.layout.stairs.empty());

  for (const nd::Vec3i& door : result.layout.doors) {
    REQUIRE(result.world.in_bounds(door));
    REQUIRE(result.world.at(door).type == static_cast<std::uint8_t>(nd::RuinsTile::Door));
    REQUIRE(nd::ruins_type_is_passable(result.world.at(door).type));
  }

  for (const nd::Vec3i& stair : result.layout.stairs) {
    REQUIRE(result.world.in_bounds(stair));
    REQUIRE(result.world.at(stair).type == static_cast<std::uint8_t>(nd::RuinsTile::Stairs));
    REQUIRE(nd::ruins_type_is_passable(result.world.at(stair).type));
  }

  // Вертикальные соединения должны иметь лестничную шахту.
  bool has_vertical = false;
  for (const nd::RuinsCorridor& corridor : result.layout.corridors) {
    if (corridor.vertical) {
      has_vertical = true;
    }
  }
  REQUIRE(has_vertical);
}

TEST_CASE("worldgen_ruins: loot, power nodes and spawn points are placed", "[worldgen_ruins]") {
  const nd::SiteParams params = make_params(32, 32, 32, 31337, 24);
  const Generated result = generate(params);

  REQUIRE(result.layout.generated);
  REQUIRE(result.layout.power_nodes.size() == result.layout.rooms.size());
  REQUIRE_FALSE(result.layout.loot.empty());
  REQUIRE_FALSE(result.layout.spawn_points.empty());

  for (const nd::Vec3i& node : result.layout.power_nodes) {
    REQUIRE(result.world.in_bounds(node));
    REQUIRE(result.world.at(node).type == static_cast<std::uint8_t>(nd::RuinsTile::PowerNode));
    REQUIRE(nd::ruins_type_is_passable(result.world.at(node).type));
  }
  for (const nd::Vec3i& loot : result.layout.loot) {
    REQUIRE(result.world.in_bounds(loot));
    REQUIRE(result.world.at(loot).type == static_cast<std::uint8_t>(nd::RuinsTile::Loot));
    REQUIRE(nd::ruins_type_is_passable(result.world.at(loot).type));
  }
  for (const nd::Vec3i& spawn : result.layout.spawn_points) {
    REQUIRE(result.world.in_bounds(spawn));
    REQUIRE(result.world.at(spawn).type == static_cast<std::uint8_t>(nd::RuinsTile::SpawnPoint));
    REQUIRE(nd::ruins_type_is_passable(result.world.at(spawn).type));
  }
}

TEST_CASE("worldgen_ruins: 32^3 and 64^3 generate under 200 ms", "[worldgen_ruins]") {
  const nd::SiteParams small = make_params(32, 32, 32, 2024, 24);
  const nd::SiteParams large = make_params(64, 64, 64, 64, 48);

  nd::World small_world;
  nd::generate_site(small_world, small);
  const auto small_start = std::chrono::steady_clock::now();
  const nd::RuinsLayout small_layout = nd::generate_ruins(small_world, small);
  const auto small_elapsed = std::chrono::steady_clock::now() - small_start;
  const auto small_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(small_elapsed).count();
  REQUIRE(small_layout.generated);
  REQUIRE(small_ms < 200);

  nd::World large_world;
  nd::generate_site(large_world, large);
  const auto large_start = std::chrono::steady_clock::now();
  const nd::RuinsLayout large_layout = nd::generate_ruins(large_world, large);
  const auto large_elapsed = std::chrono::steady_clock::now() - large_start;
  const auto large_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(large_elapsed).count();
  REQUIRE(large_layout.generated);
  REQUIRE(large_ms < 200);

  REQUIRE(large_world.size.x == 64);
  REQUIRE(large_world.size.y == 64);
  REQUIRE(large_world.size.z == 64);
}

TEST_CASE("worldgen_ruins: never writes out of bounds", "[worldgen_ruins]") {
  const nd::SiteParams params = make_params(32, 32, 32, 55, 24);
  const Generated result = generate(params);

  REQUIRE(result.world.size.x == params.size.x);
  REQUIRE(result.world.size.y == params.size.y);
  REQUIRE(result.world.size.z == params.size.z);

  REQUIRE_FALSE(result.world.in_bounds({-1, 0, 0}));
  REQUIRE_FALSE(result.world.in_bounds({32, 0, 0}));
  REQUIRE_FALSE(result.world.in_bounds({0, 32, 0}));
  REQUIRE_FALSE(result.world.in_bounds({0, 0, 32}));

  REQUIRE(result.world.at({-1, 0, 0}).type == 0);
  REQUIRE(result.world.at({32, 0, 0}).type == 0);
  REQUIRE(result.world.at({0, 32, 0}).type == 0);
  REQUIRE(result.world.at({0, 0, 32}).type == 0);

  for (const nd::RuinsRoom& room : result.layout.rooms) {
    REQUIRE(result.world.in_bounds(room.min));
    REQUIRE(result.world.in_bounds(room.max));
    REQUIRE(room.min.x >= 0);
    REQUIRE(room.min.y >= 0);
    REQUIRE(room.min.z >= 0);
    REQUIRE(room.max.x < result.world.size.x);
    REQUIRE(room.max.y < result.world.size.y);
    REQUIRE(room.max.z < result.world.size.z);
  }
}
