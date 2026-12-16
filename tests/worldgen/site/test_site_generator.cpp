// tests/worldgen/site/test_site_generator.cpp — тесты задач M3-GEN-01/M3-SITE-02.
//
// Зона: tests/worldgen/site/** (AGENTS.md §2). Покрытие:
//   * детерминизм: один seed -> одинаковые тайлы, другой seed -> отличия;
//   * биомы: крупные связные пятна без шахматной каши (доля смен
//     соседних колонок + размер наибольшей компоненты);
//   * поверхность/рельеф: surface/subsurface совпадают с site_column,
//     слой почвы под поверхностью, глубже встречаются песчаник/известняк/
//     гранит, высота поверхности меняется при terrain_amplitude > 0;
//   * водоносный горизонт: вода только ниже water table своей колонки;
//     болото поднимает зеркало воды относительно пустоши;
//   * руды: железо, медь и уголь встречаются, уголь мельче железа,
//     руда распределена по нескольким биомам;
//   * украшения: деревья и камни только выше поверхности;
//   * OOB не пишется: границы 32^3 остаются нетронутыми;
//   * 32^3 генерируется быстрее 200 мс; 64^3 поддерживается;
//   * 256x256x192 (бюджет docs/PERFORMANCE.md) < 3 с в Debug.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <vector>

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
  int sandstone = 0;
  int limestone = 0;
  int granite = 0;
  int sand = 0;
  int clay = 0;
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
        if (tile.material == static_cast<std::uint16_t>(nd::SiteMaterial::Sandstone)) {
          ++counts.sandstone;
        } else if (tile.material == static_cast<std::uint16_t>(nd::SiteMaterial::Limestone)) {
          ++counts.limestone;
        } else if (tile.material == static_cast<std::uint16_t>(nd::SiteMaterial::Granite)) {
          ++counts.granite;
        } else if (tile.material == static_cast<std::uint16_t>(nd::SiteMaterial::Sand)) {
          ++counts.sand;
        } else if (tile.material == static_cast<std::uint16_t>(nd::SiteMaterial::Clay)) {
          ++counts.clay;
        }
      }
    }
  }
  return counts;
}

std::vector<nd::SiteColumn> columns_of(const nd::SiteParams& params, const nd::SiteConfig& config) {
  const int sx = params.size.x;
  const int sy = params.size.y;
  std::vector<nd::SiteColumn> columns(static_cast<std::size_t>(sx) * sy);
  for (int y = 0; y < sy; ++y) {
    for (int x = 0; x < sx; ++x) {
      columns[static_cast<std::size_t>(y) * sx + x] = nd::site_column(params, config, x, y);
    }
  }
  return columns;
}

// Крупнейшая 4-связная компонента одного биома: доказательство, что биом не
// рассыпается на шахматные одиночные клетки.
int largest_component(const std::vector<nd::SiteColumn>& columns, int sx, int sy,
                      nd::SiteBiome target) {
  const int total = sx * sy;
  std::vector<std::uint8_t> seen(static_cast<std::size_t>(total), 0);
  std::vector<int> stack;
  int best = 0;

  for (int start = 0; start < total; ++start) {
    if (seen[static_cast<std::size_t>(start)] != 0 ||
        columns[static_cast<std::size_t>(start)].biome != target) {
      continue;
    }
    stack.clear();
    stack.push_back(start);
    seen[static_cast<std::size_t>(start)] = 1;
    int size = 0;
    while (!stack.empty()) {
      const int idx = stack.back();
      stack.pop_back();
      ++size;
      const int x = idx % sx;
      const int y = idx / sx;
      const int neighbours[4] = {x > 0 ? idx - 1 : -1, x + 1 < sx ? idx + 1 : -1,
                                 y > 0 ? idx - sx : -1, y + 1 < sy ? idx + sx : -1};
      for (const int next : neighbours) {
        if (next < 0 || seen[static_cast<std::size_t>(next)] != 0) {
          continue;
        }
        if (columns[static_cast<std::size_t>(next)].biome != target) {
          continue;
        }
        seen[static_cast<std::size_t>(next)] = 1;
        stack.push_back(next);
      }
    }
    best = std::max(best, size);
  }
  return best;
}

struct OreTelemetry {
  int iron = 0;
  int copper = 0;
  int coal = 0;
  long long iron_depth = 0;
  long long copper_depth = 0;
  long long coal_depth = 0;
};

OreTelemetry scan_ore_telemetry(const nd::World& world,
                                const std::vector<nd::SiteColumn>& columns) {
  OreTelemetry telemetry;
  const int sx = world.size.x;
  for (int z = 0; z < world.size.z; ++z) {
    for (int y = 0; y < world.size.y; ++y) {
      for (int x = 0; x < world.size.x; ++x) {
        const nd::Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                          static_cast<std::int16_t>(z)};
        const nd::Tile& tile = world.at(p);
        if (static_cast<nd::SiteTile>(tile.type) != nd::SiteTile::Ore) {
          continue;
        }
        const int depth =
            static_cast<int>(columns[static_cast<std::size_t>(y) * sx + x].surface_z) - z;
        if (tile.material == static_cast<std::uint16_t>(nd::SiteMaterial::IronOre)) {
          ++telemetry.iron;
          telemetry.iron_depth += depth;
        } else if (tile.material == static_cast<std::uint16_t>(nd::SiteMaterial::CopperOre)) {
          ++telemetry.copper;
          telemetry.copper_depth += depth;
        } else if (tile.material == static_cast<std::uint16_t>(nd::SiteMaterial::Coal)) {
          ++telemetry.coal;
          telemetry.coal_depth += depth;
        }
      }
    }
  }
  return telemetry;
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

TEST_CASE("worldgen_site: biomes are connected patches, not a checkerboard", "[worldgen_site]") {
  const nd::SiteParams params = make_params(128, 128, 48, 20251213, 32);
  const nd::SiteConfig config = nd::default_site_config(params);
  const std::vector<nd::SiteColumn> columns = columns_of(params, config);

  const int sx = params.size.x;
  const int sy = params.size.y;
  int biome_count[static_cast<int>(nd::SiteBiome::Count)] = {};
  int changes = 0;
  int edges = 0;

  for (int y = 0; y < sy; ++y) {
    for (int x = 0; x < sx; ++x) {
      const std::size_t idx = static_cast<std::size_t>(y) * sx + x;
      const nd::SiteBiome biome = columns[idx].biome;
      ++biome_count[static_cast<int>(biome)];
      if (x + 1 < sx) {
        ++edges;
        if (columns[idx + 1].biome != biome) {
          ++changes;
        }
      }
      if (y + 1 < sy) {
        ++edges;
        if (columns[idx + sx].biome != biome) {
          ++changes;
        }
      }
    }
  }

  int present = 0;
  for (const int count : biome_count) {
    if (count > 0) {
      ++present;
    }
  }
  REQUIRE(present >= 3);

  // Гладкое поле даёт мало смен: шахматная каша дала бы ~50% и больше.
  REQUIRE(changes * 100 <= edges * 20);

  for (int b = 0; b < static_cast<int>(nd::SiteBiome::Count); ++b) {
    if (biome_count[b] == 0) {
      continue;
    }
    const int largest = largest_component(columns, sx, sy, static_cast<nd::SiteBiome>(b));
    REQUIRE(largest * 2 >= biome_count[b]);
  }
}

TEST_CASE("worldgen_site: surface and layers follow the column height", "[worldgen_site]") {
  const nd::SiteParams params = make_params(64, 64, 64, 777, 48);
  const nd::SiteConfig config = nd::default_site_config(params);
  REQUIRE(config.terrain_amplitude > 0);

  const nd::World world = generate(params);
  const std::vector<nd::SiteColumn> columns = columns_of(params, config);

  int min_surface = 1 << 20;
  int max_surface = -1;
  for (int y = 0; y < 64; ++y) {
    for (int x = 0; x < 64; ++x) {
      const std::size_t idx = static_cast<std::size_t>(y) * 64 + x;
      const int surface = columns[idx].surface_z;
      min_surface = std::min(min_surface, surface);
      max_surface = std::max(max_surface, surface);
      REQUIRE(surface >= 0);
      REQUIRE(surface < 64);

      const nd::Vec3i surface_pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                                  static_cast<std::int16_t>(surface)};
      const nd::Tile& top = world.at(surface_pos);
      const nd::SiteTile top_type = static_cast<nd::SiteTile>(top.type);
      REQUIRE((top_type == nd::SiteTile::Grass || top_type == nd::SiteTile::Soil));
      const std::uint16_t material = top.material;
      REQUIRE((material == static_cast<std::uint16_t>(nd::SiteMaterial::Soil) ||
               material == static_cast<std::uint16_t>(nd::SiteMaterial::Loam) ||
               material == static_cast<std::uint16_t>(nd::SiteMaterial::Clay) ||
               material == static_cast<std::uint16_t>(nd::SiteMaterial::Sand)));

      // Первый слой под поверхностью ещё почва: пещеры начинаются глубже.
      if (surface > 0) {
        const nd::Vec3i under{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                              static_cast<std::int16_t>(surface - 1)};
        REQUIRE(world.at(under).type == static_cast<std::uint8_t>(nd::SiteTile::Soil));
      }
    }
  }

  // Рельеф действительно неровный, а не одна плоскость.
  REQUIRE(max_surface > min_surface);

  const TileCounts counts = scan_world(world);
  REQUIRE(counts.sandstone > 0);
  REQUIRE(counts.limestone > 0);
  REQUIRE(counts.granite > 0);
  REQUIRE(counts.cave > 0);
}

TEST_CASE("worldgen_site: water stays below each column's water table", "[worldgen_site]") {
  const nd::SiteParams params = make_params(96, 96, 64, 4242, 48);
  const nd::SiteConfig config = nd::default_site_config(params);
  const nd::World world = generate(params);
  const std::vector<nd::SiteColumn> columns = columns_of(params, config);

  std::vector<int> water_per_column(columns.size(), 0);
  int water_tiles = 0;
  for (int z = 0; z < world.size.z; ++z) {
    for (int y = 0; y < world.size.y; ++y) {
      for (int x = 0; x < world.size.x; ++x) {
        const nd::Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                          static_cast<std::int16_t>(z)};
        const nd::Tile& tile = world.at(p);
        if (tile.liquid != nd::kSiteFluidWater) {
          continue;
        }
        ++water_tiles;
        const std::size_t idx = static_cast<std::size_t>(y) * world.size.x + x;
        REQUIRE(z <= columns[idx].water_table_z);
        ++water_per_column[idx];
      }
    }
  }
  REQUIRE(water_tiles > 0);

  int wetland_count = 0;
  int barren_count = 0;
  long long wetland_z = 0;
  long long barren_z = 0;
  for (std::size_t i = 0; i < columns.size(); ++i) {
    if (columns[i].water_table_z < 0) {
      continue;
    }
    REQUIRE(water_per_column[i] > 0);
    if (columns[i].biome == nd::SiteBiome::Wetland) {
      ++wetland_count;
      wetland_z += columns[i].water_table_z;
    } else if (columns[i].biome == nd::SiteBiome::Barren) {
      ++barren_count;
      barren_z += columns[i].water_table_z;
    }
  }
  REQUIRE(wetland_count > 0);
  REQUIRE(barren_count > 0);
  // Болото поднимает зеркало (z больше = ближе к поверхности).
  REQUIRE(wetland_z * barren_count > barren_z * wetland_count);
}

TEST_CASE("worldgen_site: ores follow depth bands and biomes", "[worldgen_site]") {
  const nd::SiteParams params = make_params(96, 96, 96, 9001, 72);
  const nd::SiteConfig config = nd::default_site_config(params);
  const nd::World world = generate(params);
  const std::vector<nd::SiteColumn> columns = columns_of(params, config);

  const TileCounts counts = scan_world(world);
  REQUIRE(counts.ore > 0);
  REQUIRE(counts.iron > 0);
  REQUIRE(counts.copper > 0);
  REQUIRE(counts.coal > 0);

  const OreTelemetry telemetry = scan_ore_telemetry(world, columns);
  REQUIRE(telemetry.coal > 0);
  REQUIRE(telemetry.iron > 0);
  REQUIRE(telemetry.copper > 0);

  // Уголь мельче железа (средняя глубина от поверхности своей колонки).
  REQUIRE(telemetry.coal_depth * telemetry.iron < telemetry.iron_depth * telemetry.coal);

  // Руда встречается в нескольких биомах, а не только в одном.
  int ore_biomes[static_cast<int>(nd::SiteBiome::Count)] = {};
  int biome_seen[static_cast<int>(nd::SiteBiome::Count)] = {};
  for (const nd::SiteColumn& column : columns) {
    biome_seen[static_cast<int>(column.biome)] = 1;
  }
  int present_biomes = 0;
  for (const int seen : biome_seen) {
    present_biomes += seen;
  }

  for (int z = 0; z < world.size.z; ++z) {
    for (int y = 0; y < world.size.y; ++y) {
      for (int x = 0; x < world.size.x; ++x) {
        const nd::Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                          static_cast<std::int16_t>(z)};
        if (static_cast<nd::SiteTile>(world.at(p).type) == nd::SiteTile::Ore) {
          const std::size_t idx = static_cast<std::size_t>(y) * world.size.x + x;
          ore_biomes[static_cast<int>(columns[idx].biome)] = 1;
        }
      }
    }
  }
  int ore_biome_count = 0;
  for (const int seen : ore_biomes) {
    ore_biome_count += seen;
  }
  REQUIRE(ore_biome_count >= std::min(2, present_biomes));
}

TEST_CASE("worldgen_site: trees and rocks decorate only above the surface", "[worldgen_site]") {
  const nd::SiteParams params = make_params(96, 96, 72, 31337, 48);
  const nd::SiteConfig config = nd::default_site_config(params);
  const nd::World world = generate(params);
  const std::vector<nd::SiteColumn> columns = columns_of(params, config);

  const TileCounts counts = scan_world(world);
  REQUIRE(counts.tree > 0);
  REQUIRE(counts.rock > 0);

  for (int z = 0; z < world.size.z; ++z) {
    for (int y = 0; y < world.size.y; ++y) {
      for (int x = 0; x < world.size.x; ++x) {
        const nd::Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                          static_cast<std::int16_t>(z)};
        const nd::SiteTile type = static_cast<nd::SiteTile>(world.at(p).type);
        if (type != nd::SiteTile::Tree && type != nd::SiteTile::Rock) {
          continue;
        }
        const std::size_t idx = static_cast<std::size_t>(y) * world.size.x + x;
        REQUIRE(z > columns[idx].surface_z);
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
  const nd::SiteConfig config = nd::default_site_config(params);
  const nd::World world = generate(params);
  const std::vector<nd::SiteColumn> columns = columns_of(params, config);

  REQUIRE(world.size.x == 64);
  REQUIRE(world.size.y == 64);
  REQUIRE(world.size.z == 64);

  for (int y = 0; y < 64; ++y) {
    for (int x = 0; x < 64; ++x) {
      const std::size_t idx = static_cast<std::size_t>(y) * 64 + x;
      const int surface = columns[idx].surface_z;
      const nd::Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                        static_cast<std::int16_t>(surface)};
      const nd::SiteTile type = static_cast<nd::SiteTile>(world.at(p).type);
      REQUIRE((type == nd::SiteTile::Grass || type == nd::SiteTile::Soil));
    }
  }

  const TileCounts counts = scan_world(world);
  REQUIRE(counts.stone > 0);
  REQUIRE(counts.water > 0);
}

TEST_CASE("worldgen_site: 256x256x192 generates under 3 s in Debug", "[worldgen_site]") {
  const nd::SiteParams params = make_params(256, 256, 192, 424242, 160);

  const auto start = std::chrono::steady_clock::now();
  nd::World world;
  nd::generate_site(world, params);
  const auto elapsed = std::chrono::steady_clock::now() - start;

  const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
  REQUIRE(world.size.x == 256);
  REQUIRE(world.size.y == 256);
  REQUIRE(world.size.z == 192);
#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  REQUIRE(elapsed_ms < 12000);
#else
  REQUIRE(elapsed_ms < 3000);
#endif
}
