// tests/worldgen/site/test_site_generator.cpp — тесты задачи M3-GEN-01.
//
// Зона: tests/worldgen/site/** (AGENTS.md §2). Покрытие:
//   * детерминизм: один seed -> одинаковые тайлы, другой seed -> отличия;
//   * поверхность/слои: grass/soil на surface_z, почва под ним, камень глубже;
//   * водоносный горизонт: вода только ниже water table и она есть;
//   * руды: железо, медь и уголь встречаются;
//   * украшения поверхности: деревья и камни, деревья только выше surface_z;
//   * OOB не пишется: границы 32^3 остаются нетронутыми;
//   * 32^3 генерируется быстрее 200 мс; 64^3 поддерживается.

#include <chrono>
#include <cstdint>

#include "contracts/core.hpp"
#include "contracts/world.hpp"
#include "contracts/worldgen.hpp"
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

nd::World generate(const nd::SiteParams& params) {
  nd::World world;
  nd::generate_site(world, params);
  return world;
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
        if (ta.type != tb.type || ta.material != tb.material || ta.liquid != tb.liquid ||
            ta.liquid_level != tb.liquid_level) {
          return false;
        }
      }
    }
  }
  return true;
}

struct TileCounts {
  int grass = 0;
  int soil = 0;
  int stone = 0;
  int ore = 0;
  int cave = 0;
  int tree = 0;
  int rock = 0;
  int water = 0;
  int iron = 0;
  int copper = 0;
  int coal = 0;
};

TileCounts scan_world(const nd::World& world) {
  TileCounts counts;
  for (int z = 0; z < world.size.z; ++z) {
    for (int y = 0; y < world.size.y; ++y) {
      for (int x = 0; x < world.size.x; ++x) {
        const nd::Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                          static_cast<std::int16_t>(z)};
        const nd::Tile& tile = world.at(p);
        switch (static_cast<nd::SiteTile>(tile.type)) {
        case nd::SiteTile::Grass:
          ++counts.grass;
          break;
        case nd::SiteTile::Soil:
          ++counts.soil;
          break;
        case nd::SiteTile::Stone:
          ++counts.stone;
          break;
        case nd::SiteTile::Ore:
          ++counts.ore;
          if (tile.material == static_cast<std::uint16_t>(nd::SiteMaterial::IronOre)) {
            ++counts.iron;
          } else if (tile.material == static_cast<std::uint16_t>(nd::SiteMaterial::CopperOre)) {
            ++counts.copper;
          } else if (tile.material == static_cast<std::uint16_t>(nd::SiteMaterial::Coal)) {
            ++counts.coal;
          }
          break;
        case nd::SiteTile::Cave:
          ++counts.cave;
          break;
        case nd::SiteTile::Tree:
          ++counts.tree;
          break;
        case nd::SiteTile::Rock:
          ++counts.rock;
          break;
        default:
          break;
        }
        if (tile.liquid == nd::kSiteFluidWater) {
          ++counts.water;
        }
      }
    }
  }
  return counts;
}

bool any_material_at(const nd::World& world, int z, nd::SiteMaterial material) {
  for (int y = 0; y < world.size.y; ++y) {
    for (int x = 0; x < world.size.x; ++x) {
      const nd::Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                        static_cast<std::int16_t>(z)};
      if (world.at(p).material == static_cast<std::uint16_t>(material)) {
        return true;
      }
    }
  }
  return false;
}

int rock_tiles_at(const nd::World& world, int z) {
  int rocks = 0;
  for (int y = 0; y < world.size.y; ++y) {
    for (int x = 0; x < world.size.x; ++x) {
      const nd::Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                        static_cast<std::int16_t>(z)};
      const nd::SiteTile type = static_cast<nd::SiteTile>(world.at(p).type);
      if (type == nd::SiteTile::Stone || type == nd::SiteTile::Ore) {
        ++rocks;
      }
    }
  }
  return rocks;
}

} // namespace

TEST_CASE("worldgen_site: same seed is deterministic, different seed differs", "[worldgen_site]") {
  const nd::SiteParams params = make_params(32, 32, 32, 123456, 24);

  const nd::World first = generate(params);
  const nd::World second = generate(params);
  REQUIRE(same_size(first, second));
  REQUIRE(tiles_equal(first, second));

  nd::SiteParams other = params;
  other.seed = params.seed + 1;
  const nd::World different = generate(other);
  REQUIRE_FALSE(tiles_equal(first, different));
}

TEST_CASE("worldgen_site: surface is grass/soil and layers descend to stone", "[worldgen_site]") {
  const nd::SiteParams params = make_params(32, 32, 32, 777, 24);
  const nd::World world = generate(params);
  const nd::SiteConfig config = nd::default_site_config(params);

  REQUIRE(nd::site_surface_z(params) == 24);

  // Поверхность и первый слой почвы стабильны во всех колонках.
  for (int y = 0; y < 32; ++y) {
    for (int x = 0; x < 32; ++x) {
      const nd::Vec3i surface{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 24};
      const nd::SiteTile surface_type = static_cast<nd::SiteTile>(world.at(surface).type);
      REQUIRE((surface_type == nd::SiteTile::Grass || surface_type == nd::SiteTile::Soil));
      const std::uint16_t material = world.at(surface).material;
      REQUIRE((material == static_cast<std::uint16_t>(nd::SiteMaterial::Soil) ||
               material == static_cast<std::uint16_t>(nd::SiteMaterial::Loam)));

      const nd::Vec3i under{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 23};
      REQUIRE(world.at(under).type == static_cast<std::uint8_t>(nd::SiteTile::Soil));
    }
  }

  // Глубже почвы залегают песчаник, известняк и гранит. Пещеры могут вырезать
  // часть колонок, поэтому требуем большинство коренной породы, а не 100%.
  REQUIRE(rock_tiles_at(world, 24 - (config.soil_depth + 1)) > 32 * 32 / 2);
  REQUIRE(rock_tiles_at(world, 24 - (config.soil_depth + config.sandstone_depth + 1)) >
          32 * 32 / 2);
  REQUIRE(rock_tiles_at(world, 8) > 32 * 32 / 2);

  REQUIRE(any_material_at(world, 24 - (config.soil_depth + 1), nd::SiteMaterial::Sandstone));
  REQUIRE(any_material_at(world, 24 - (config.soil_depth + config.sandstone_depth + 1),
                          nd::SiteMaterial::Limestone));
  REQUIRE(any_material_at(world, 8, nd::SiteMaterial::Granite));
}

TEST_CASE("worldgen_site: water sits only below the water table and exists", "[worldgen_site]") {
  const nd::SiteParams params = make_params(32, 32, 32, 4242, 24);
  const nd::SiteConfig config = nd::default_site_config(params);
  const std::int16_t water_table = nd::site_water_table_z(params, config);
  REQUIRE(water_table >= 0);

  const nd::World world = generate(params);
  int water_tiles = 0;
  for (int z = 0; z < 32; ++z) {
    for (int y = 0; y < 32; ++y) {
      for (int x = 0; x < 32; ++x) {
        const nd::Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                          static_cast<std::int16_t>(z)};
        if (world.at(p).liquid == nd::kSiteFluidWater) {
          ++water_tiles;
          REQUIRE(z <= water_table);
        }
      }
    }
  }
  REQUIRE(water_tiles > 0);
}

TEST_CASE("worldgen_site: iron, copper and coal veins occur", "[worldgen_site]") {
  const nd::SiteParams params = make_params(32, 32, 32, 9001, 24);
  const nd::World world = generate(params);
  const TileCounts counts = scan_world(world);

  REQUIRE(counts.ore > 0);
  REQUIRE(counts.iron > 0);
  REQUIRE(counts.copper > 0);
  REQUIRE(counts.coal > 0);
}

TEST_CASE("worldgen_site: trees and rocks decorate only the surface", "[worldgen_site]") {
  const nd::SiteParams params = make_params(32, 32, 32, 31337, 24);
  const nd::World world = generate(params);
  const TileCounts counts = scan_world(world);

  REQUIRE(counts.tree > 0);
  REQUIRE(counts.rock > 0);

  for (int z = 0; z < 32; ++z) {
    for (int y = 0; y < 32; ++y) {
      for (int x = 0; x < 32; ++x) {
        const nd::Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                          static_cast<std::int16_t>(z)};
        if (world.at(p).type == static_cast<std::uint8_t>(nd::SiteTile::Tree)) {
          REQUIRE(z > 24); // дерево стоит над поверхностью, не в грунте
        }
      }
    }
  }
}

TEST_CASE("worldgen_site: out-of-bounds coordinates are never written", "[worldgen_site]") {
  const nd::SiteParams params = make_params(32, 32, 32, 55, 24);
  nd::World world = generate(params);

  REQUIRE_FALSE(world.in_bounds({-1, 0, 0}));
  REQUIRE_FALSE(world.in_bounds({32, 0, 0}));
  REQUIRE_FALSE(world.in_bounds({0, 32, 0}));
  REQUIRE_FALSE(world.in_bounds({0, 0, 32}));

  // OOB-чтение отдаёт нетронутый fallback-тайл, а не данные генерации.
  REQUIRE(world.at({-1, 0, 0}).type == 0);
  REQUIRE(world.at({32, 0, 0}).type == 0);
  REQUIRE(world.at({0, 32, 0}).type == 0);
  REQUIRE(world.at({0, 0, 32}).type == 0);

  REQUIRE(world.chunk({2, 0, 0}) == nullptr);
  REQUIRE(world.chunk({0, 2, 0}) == nullptr);
  REQUIRE(world.chunk({0, 0, 2}) == nullptr);
}

TEST_CASE("worldgen_site: 32^3 generates under 200 ms", "[worldgen_site]") {
  const nd::SiteParams params = make_params(32, 32, 32, 2024, 24);

  const auto start = std::chrono::steady_clock::now();
  nd::World world;
  nd::generate_site(world, params);
  const auto elapsed = std::chrono::steady_clock::now() - start;

  const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
  REQUIRE(elapsed_ms < 200);
  REQUIRE(world.size.z == 32);
}

TEST_CASE("worldgen_site: 64^3 parameters are supported", "[worldgen_site]") {
  const nd::SiteParams params = make_params(64, 64, 64, 64, 48);
  const nd::World world = generate(params);

  REQUIRE(world.size.x == 64);
  REQUIRE(world.size.y == 64);
  REQUIRE(world.size.z == 64);

  for (int y = 0; y < 64; ++y) {
    for (int x = 0; x < 64; ++x) {
      const nd::Vec3i surface{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 48};
      const nd::SiteTile type = static_cast<nd::SiteTile>(world.at(surface).type);
      REQUIRE((type == nd::SiteTile::Grass || type == nd::SiteTile::Soil));
    }
  }

  const TileCounts counts = scan_world(world);
  REQUIRE(counts.stone > 0);
  REQUIRE(counts.water > 0);
}
