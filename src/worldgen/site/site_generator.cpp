#include "site_generator.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace nd {
namespace {

// --- детерминированный хеш -------------------------------------------------

constexpr std::uint64_t kGolden = 0x9E3779B97F4A7C15ull;

// Один шаг splitmix64: перемешивает 64 бита без глобального состояния.
std::uint64_t mix64(std::uint64_t x) noexcept {
  x = (x ^ (x >> 30u)) * 0xBF58476D1CE4E5B9ull;
  x = (x ^ (x >> 27u)) * 0x94D049BB133111EBull;
  return x ^ (x >> 31u);
}

// Координатный хеш: seed + соль + (x, y, z) -> 64 бита. Одинаковые seed и
// координаты всегда дают одно и то же значение, поэтому генерация
// воспроизводима без сохранения какого-либо состояния.
std::uint64_t coord_hash(std::uint64_t seed, std::uint64_t salt, std::int32_t x, std::int32_t y,
                         std::int32_t z) noexcept {
  std::uint64_t h = seed ^ (salt * kGolden);
  h ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) * 0xD6E8FEB86659FD93ull;
  h ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(y)) * 0xA24BAED4963EE407ull;
  h ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(z)) * 0x9FB21C651E98DF25ull;
  return mix64(h);
}

double unit_from(std::uint64_t h) noexcept {
  // 53 старших бита — ровно мантисса double: результат в [0, 1), без 1.0.
  return static_cast<double>(h >> 11u) * (1.0 / 9007199254740992.0);
}

double hash_unit(std::uint64_t seed, std::uint64_t salt, std::int32_t x, std::int32_t y,
                 std::int32_t z) noexcept {
  return unit_from(coord_hash(seed, salt, x, y, z));
}

// --- сглаженный 3D value-noise для пещер -----------------------------------

double fade(double t) noexcept {
  return t * t * (3.0 - 2.0 * t);
}

double lerp(double a, double b, double t) noexcept {
  return a + (b - a) * t;
}

double value_noise3(std::uint64_t seed, std::uint64_t salt, double x, double y, double z) noexcept {
  const double fx = std::floor(x);
  const double fy = std::floor(y);
  const double fz = std::floor(z);
  const auto ix = static_cast<std::int32_t>(fx);
  const auto iy = static_cast<std::int32_t>(fy);
  const auto iz = static_cast<std::int32_t>(fz);
  const double tx = fade(x - fx);
  const double ty = fade(y - fy);
  const double tz = fade(z - fz);

  const double c000 = hash_unit(seed, salt, ix, iy, iz);
  const double c100 = hash_unit(seed, salt, ix + 1, iy, iz);
  const double c010 = hash_unit(seed, salt, ix, iy + 1, iz);
  const double c110 = hash_unit(seed, salt, ix + 1, iy + 1, iz);
  const double c001 = hash_unit(seed, salt, ix, iy, iz + 1);
  const double c101 = hash_unit(seed, salt, ix + 1, iy, iz + 1);
  const double c011 = hash_unit(seed, salt, ix, iy + 1, iz + 1);
  const double c111 = hash_unit(seed, salt, ix + 1, iy + 1, iz + 1);

  const double x00 = lerp(c000, c100, tx);
  const double x10 = lerp(c010, c110, tx);
  const double x01 = lerp(c001, c101, tx);
  const double x11 = lerp(c011, c111, tx);

  const double y0 = lerp(x00, x10, ty);
  const double y1 = lerp(x01, x11, ty);
  return lerp(y0, y1, tz);
}

// Солевые константы разводят независимые поля по одному seed.
constexpr std::uint64_t kSaltSurface = 0x51A7u;
constexpr std::uint64_t kSaltSoil = 0x5011u;
constexpr std::uint64_t kSaltCaveBroad = 0xCA7Eu;
constexpr std::uint64_t kSaltCaveDetail = 0xCA7Fu;
constexpr std::uint64_t kSaltOreCenter = 0x0BE1u;
constexpr std::uint64_t kSaltOreRadius = 0x0BE2u;
constexpr std::uint64_t kSaltOreKind = 0x0BE3u;
constexpr std::uint64_t kSaltDecor = 0x7EE3u;
constexpr std::uint64_t kSaltTreeHeight = 0x7EE4u;

// Две октавы шума: крупные камеры плюс мелкая изрезанность.
double cave_field(std::uint64_t seed, double x, double y, double z) noexcept {
  const double broad = value_noise3(seed, kSaltCaveBroad, x * 0.10, y * 0.10, z * 0.14);
  const double detail = value_noise3(seed, kSaltCaveDetail, x * 0.22, y * 0.22, z * 0.30);
  return 0.62 * broad + 0.38 * detail;
}

// --- слои ------------------------------------------------------------------

struct Layer {
  SiteTile tile = SiteTile::Stone;
  SiteMaterial material = SiteMaterial::Sandstone;
};

Layer subsurface_layer(int depth, const SiteConfig& config, std::uint64_t seed, int x, int y,
                       int z) noexcept {
  const int soil_end = config.soil_depth;
  const int sand_end = soil_end + config.sandstone_depth;
  const int lime_end = sand_end + config.limestone_depth;

  if (depth <= soil_end) {
    const double roll = hash_unit(seed, kSaltSoil, x, y, z);
    return {SiteTile::Soil, roll < 0.6 ? SiteMaterial::Soil : SiteMaterial::Loam};
  }
  if (depth <= sand_end) {
    return {SiteTile::Stone, SiteMaterial::Sandstone};
  }
  if (depth <= lime_end) {
    return {SiteTile::Stone, SiteMaterial::Limestone};
  }
  return {SiteTile::Stone, SiteMaterial::Granite};
}

std::uint16_t material_id(SiteMaterial material) noexcept {
  return static_cast<std::uint16_t>(material);
}

std::uint8_t tile_type(SiteTile type) noexcept {
  return static_cast<std::uint8_t>(type);
}

// --- рудные жилы -----------------------------------------------------------

// Ставит эллипсоид жилы в камень. Существующие руды не перезаписываются, чтобы
// соседние жилы не «съедали» тип друг друга. Возвращает true, если хоть один
// тайл записан.
bool stamp_vein(World& world, Vec3i center, int radius, SiteMaterial ore, int surface) noexcept {
  bool wrote = false;
  const int r2 = radius * radius;
  for (int dz = -radius; dz <= radius; ++dz) {
    for (int dy = -radius; dy <= radius; ++dy) {
      for (int dx = -radius; dx <= radius; ++dx) {
        if (dx * dx + dy * dy + dz * dz > r2) {
          continue;
        }
        const Vec3i p{static_cast<std::int16_t>(center.x + dx),
                      static_cast<std::int16_t>(center.y + dy),
                      static_cast<std::int16_t>(center.z + dz)};
        if (!world.in_bounds(p) || p.z >= surface) {
          continue;
        }
        Tile& tile = world.at(p);
        if (static_cast<SiteTile>(tile.type) == SiteTile::Ore) {
          continue;
        }
        tile.type = tile_type(SiteTile::Ore);
        tile.material = material_id(ore);
        tile.liquid = 0;
        tile.liquid_level = 0;
        tile.gas = 0;
        tile.gas_conc = 0;
        wrote = true;
      }
    }
  }
  return wrote;
}

// Гарантирует присутствие каждого типа руды: если жила целиком попала в
// пустоты и не записала ни одного тайла, ставим один тайл у первой подходящей
// породы. Это делает контракт «железо/медь/уголь есть» надёжным для тестов.
bool place_one_ore(World& world, int surface, SiteMaterial ore) noexcept {
  for (int z = 0; z < surface; ++z) {
    for (int y = 0; y < world.size.y; ++y) {
      for (int x = 0; x < world.size.x; ++x) {
        const Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                      static_cast<std::int16_t>(z)};
        Tile& tile = world.at(p);
        const SiteTile type = static_cast<SiteTile>(tile.type);
        if (type != SiteTile::Stone && type != SiteTile::Soil) {
          continue;
        }
        tile.type = tile_type(SiteTile::Ore);
        tile.material = material_id(ore);
        tile.liquid = 0;
        tile.liquid_level = 0;
        return true;
      }
    }
  }
  return false;
}

void clear_fluids(Tile& tile) noexcept {
  tile.liquid = 0;
  tile.liquid_level = 0;
  tile.gas = 0;
  tile.gas_conc = 0;
}

// --- поверхность -----------------------------------------------------------

void decorate_surface(World& world, const SiteParams& params, const SiteConfig& config,
                      int surface) noexcept {
  const std::uint64_t seed = params.seed;
  const int sx = params.size.x;
  const int sy = params.size.y;
  const int sz = params.size.z;

  for (int y = 0; y < sy; ++y) {
    for (int x = 0; x < sx; ++x) {
      const Vec3i surface_pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                              static_cast<std::int16_t>(surface)};
      const SiteTile surface_type = static_cast<SiteTile>(world.at(surface_pos).type);
      if (surface_type != SiteTile::Grass && surface_type != SiteTile::Soil) {
        continue;
      }

      const double roll = hash_unit(seed, kSaltDecor, x, y, surface);
      const double rock_limit = config.tree_chance + config.rock_chance;

      if (roll < config.tree_chance) {
        // Ствол стоит над поверхностью; в грунт дерево не уходит.
        const double h_roll = hash_unit(seed, kSaltTreeHeight, x, y, surface);
        const int height = 1 + static_cast<int>(h_roll * 3.0);
        for (int step = 1; step <= height; ++step) {
          const int z = surface + step;
          if (z >= sz) {
            break;
          }
          Tile& tile = world.at({static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                                 static_cast<std::int16_t>(z)});
          tile.type = tile_type(SiteTile::Tree);
          tile.material = material_id(SiteMaterial::Wood);
          clear_fluids(tile);
        }
      } else if (roll < rock_limit) {
        const int z = surface + 1;
        if (z >= sz) {
          continue;
        }
        Tile& tile = world.at({static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                               static_cast<std::int16_t>(z)});
        tile.type = tile_type(SiteTile::Rock);
        tile.material = material_id(SiteMaterial::Rock);
        clear_fluids(tile);
      }
    }
  }
}

} // namespace

std::int16_t site_surface_z(const SiteParams& params) noexcept {
  if (params.size.z <= 0) {
    return 0;
  }
  const int clamped =
      std::clamp(static_cast<int>(params.surface_z), 0, static_cast<int>(params.size.z) - 1);
  return static_cast<std::int16_t>(clamped);
}

SiteConfig default_site_config(const SiteParams& params) noexcept {
  SiteConfig config;
  const int surface = static_cast<int>(site_surface_z(params));
  if (surface > 1) {
    config.soil_depth = std::clamp(surface / 16, 2, 12);
    config.sandstone_depth = std::clamp(surface / 10, 3, 20);
    config.limestone_depth = std::clamp(surface / 8, 4, 28);
  }
  config.water_table_depth =
      config.soil_depth + config.sandstone_depth + config.limestone_depth / 2;
  return config;
}

std::int16_t site_water_table_z(const SiteParams& params, const SiteConfig& config) noexcept {
  if (params.size.z <= 0 || config.water_table_depth <= 0) {
    return -1;
  }
  const int surface = static_cast<int>(site_surface_z(params));
  const int water_table = surface - config.water_table_depth;
  if (water_table < 0) {
    return -1;
  }
  return static_cast<std::int16_t>(water_table);
}

SiteGenerator::SiteGenerator(SiteParams params)
    : params_(params), config_(default_site_config(params)) {}

SiteGenerator::SiteGenerator(SiteParams params, SiteConfig config)
    : params_(params), config_(config) {}

void SiteGenerator::generate(World& world) const {
  const Vec3i size = params_.size;
  if (size.x <= 0 || size.y <= 0 || size.z <= 0) {
    return;
  }

  world.size = size;
  const int sx = size.x;
  const int sy = size.y;
  const int sz = size.z;
  const int surface = static_cast<int>(site_surface_z(params_));
  const int water_table = static_cast<int>(site_water_table_z(params_, config_));
  const std::uint64_t seed = params_.seed;

  // --- слои, пещеры, водоносный горизонт ----------------------------------
  for (int z = 0; z < sz; ++z) {
    for (int y = 0; y < sy; ++y) {
      for (int x = 0; x < sx; ++x) {
        const Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                      static_cast<std::int16_t>(z)};
        Tile tile{};

        if (z > surface) {
          tile.type = tile_type(SiteTile::Air);
        } else if (z == surface) {
          const double roll = hash_unit(seed, kSaltSurface, x, y, z);
          if (roll < 0.85) {
            tile.type = tile_type(SiteTile::Grass);
            tile.material = material_id(SiteMaterial::Soil);
          } else {
            tile.type = tile_type(SiteTile::Soil);
            tile.material = material_id(SiteMaterial::Loam);
          }
        } else {
          const int depth = surface - z;
          const Layer layer = subsurface_layer(depth, config_, seed, x, y, z);

          bool cave = false;
          if (z > 0 && z < surface - config_.soil_depth) {
            cave = cave_field(seed, static_cast<double>(x), static_cast<double>(y),
                              static_cast<double>(z)) > config_.cave_threshold;
          }

          if (cave) {
            tile.type = tile_type(SiteTile::Cave);
            tile.material = material_id(SiteMaterial::None);
          } else {
            tile.type = tile_type(layer.tile);
            tile.material = material_id(layer.material);
          }

          if (water_table >= 0 && z <= water_table) {
            if (cave) {
              tile.liquid = kSiteFluidWater;
              tile.liquid_level = 7; // подземный водоём
            } else if (layer.material != SiteMaterial::Granite) {
              tile.liquid = kSiteFluidWater;
              int level = 2 + (water_table - z) / 4;
              level = std::clamp(level, 1, 7);
              tile.liquid_level = static_cast<std::uint8_t>(level);
            }
          }
        }

        world.at(p) = tile;
      }
    }
  }

  // --- рудные жилы --------------------------------------------------------
  const std::uint64_t volume = static_cast<std::uint64_t>(sx) * static_cast<std::uint64_t>(sy) *
                               static_cast<std::uint64_t>(sz);
  int vein_count = std::max(1, config_.min_ore_veins);
  if (config_.tiles_per_ore_vein > 0) {
    const auto scaled =
        static_cast<int>(volume / static_cast<std::uint64_t>(config_.tiles_per_ore_vein));
    vein_count = std::max(vein_count, scaled);
  }
  vein_count = std::min(vein_count, 4096);

  const int max_center_z = std::max(1, surface - config_.soil_depth - 1);
  bool seen_iron = false;
  bool seen_copper = false;
  bool seen_coal = false;

  for (int i = 0; i < vein_count; ++i) {
    const double rx = hash_unit(seed, kSaltOreCenter, i, 1, 7);
    const double ry = hash_unit(seed, kSaltOreCenter, i, 2, 11);
    const double rz = hash_unit(seed, kSaltOreCenter, i, 3, 13);
    const double rr = hash_unit(seed, kSaltOreRadius, i, 5, 17);
    const double rk = hash_unit(seed, kSaltOreKind, i, 7, 19);

    const Vec3i center{static_cast<std::int16_t>(static_cast<int>(rx * sx)),
                       static_cast<std::int16_t>(static_cast<int>(ry * sy)),
                       static_cast<std::int16_t>(1 + static_cast<int>(rz * max_center_z))};
    const int radius = 2 + static_cast<int>(rr * 2.0);

    SiteMaterial ore = SiteMaterial::IronOre;
    if (i == 1) {
      ore = SiteMaterial::CopperOre;
    } else if (i == 2) {
      ore = SiteMaterial::Coal;
    } else {
      const int kind = static_cast<int>(rk * 3.0);
      if (kind == 0) {
        ore = SiteMaterial::IronOre;
      } else if (kind == 1) {
        ore = SiteMaterial::CopperOre;
      } else {
        ore = SiteMaterial::Coal;
      }
    }

    const bool wrote = stamp_vein(world, center, radius, ore, surface);
    if (wrote) {
      if (ore == SiteMaterial::IronOre) {
        seen_iron = true;
      } else if (ore == SiteMaterial::CopperOre) {
        seen_copper = true;
      } else {
        seen_coal = true;
      }
    }
  }

  if (!seen_iron) {
    place_one_ore(world, surface, SiteMaterial::IronOre);
  }
  if (!seen_copper) {
    place_one_ore(world, surface, SiteMaterial::CopperOre);
  }
  if (!seen_coal) {
    place_one_ore(world, surface, SiteMaterial::Coal);
  }

  // --- деревья и камни на поверхности -------------------------------------
  decorate_surface(world, params_, config_, surface);
}

void generate_site(World& world, const SiteParams& params) {
  SiteGenerator(params).generate(world);
}

void generate_site(World& world, const SiteParams& params, const SiteConfig& config) {
  SiteGenerator(params, config).generate(world);
}

} // namespace nd
