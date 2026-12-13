#include "site_generator.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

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

std::uint64_t coord_hash2(std::uint64_t seed, std::uint64_t salt, std::int32_t x,
                          std::int32_t y) noexcept {
  std::uint64_t h = seed ^ (salt * kGolden);
  h ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) * 0xD6E8FEB86659FD93ull;
  h ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(y)) * 0xA24BAED4963EE407ull;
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

double hash_unit2(std::uint64_t seed, std::uint64_t salt, std::int32_t x, std::int32_t y) noexcept {
  return unit_from(coord_hash2(seed, salt, x, y));
}

// --- сглаженный value-noise ------------------------------------------------

double fade(double t) noexcept {
  return t * t * (3.0 - 2.0 * t);
}

double lerp(double a, double b, double t) noexcept {
  return a + (b - a) * t;
}

// 2D value-noise: крупные связные пятна рельефа/биомов без шахматной каши.
double value_noise2(std::uint64_t seed, std::uint64_t salt, double x, double y) noexcept {
  const double fx = std::floor(x);
  const double fy = std::floor(y);
  const auto ix = static_cast<std::int32_t>(fx);
  const auto iy = static_cast<std::int32_t>(fy);
  const double tx = fade(x - fx);
  const double ty = fade(y - fy);

  const double c00 = hash_unit2(seed, salt, ix, iy);
  const double c10 = hash_unit2(seed, salt, ix + 1, iy);
  const double c01 = hash_unit2(seed, salt, ix, iy + 1);
  const double c11 = hash_unit2(seed, salt, ix + 1, iy + 1);

  return lerp(lerp(c00, c10, tx), lerp(c01, c11, tx), ty);
}

// Две октавы: основной рисунок + мелкая детализация, обе низкочастотные.
double fbm2(std::uint64_t seed, std::uint64_t salt_a, std::uint64_t salt_b, double x,
            double y) noexcept {
  const double broad = value_noise2(seed, salt_a, x, y);
  const double detail = value_noise2(seed, salt_b, x * 2.17, y * 2.17);
  return 0.68 * broad + 0.32 * detail;
}

// Сглаженный 3D value-noise для пещер.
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
constexpr std::uint64_t kSaltHeightBroad = 0x4E11u;
constexpr std::uint64_t kSaltHeightDetail = 0x4E12u;
constexpr std::uint64_t kSaltBiomeBroad = 0x8B10u;
constexpr std::uint64_t kSaltBiomeDetail = 0x8B11u;
constexpr std::uint64_t kSaltCaveBroad = 0xCA7Eu;
constexpr std::uint64_t kSaltCaveDetail = 0xCA7Fu;
constexpr std::uint64_t kSaltOreCenter = 0x0BE1u;
constexpr std::uint64_t kSaltOreRadius = 0x0BE2u;
constexpr std::uint64_t kSaltOreKind = 0x0BE3u;
constexpr std::uint64_t kSaltOreBiome = 0x0BE4u;
constexpr std::uint64_t kSaltOreDepth = 0x0BE5u;
constexpr std::uint64_t kSaltDecor = 0x7EE3u;
constexpr std::uint64_t kSaltTreeHeight = 0x7EE4u;

// Две октавы шума: крупные камеры плюс мелкая изрезанность.
double cave_field(std::uint64_t seed, double x, double y, double z) noexcept {
  const double broad = value_noise3(seed, kSaltCaveBroad, x * 0.10, y * 0.10, z * 0.14);
  const double detail = value_noise3(seed, kSaltCaveDetail, x * 0.22, y * 0.22, z * 0.30);
  return 0.62 * broad + 0.38 * detail;
}

// --- колонки: рельеф, биом, вода -------------------------------------------

struct ColumnInfo {
  int surface = 0;
  int water_table = -1;
  SiteBiome biome = SiteBiome::Grassland;
};

// Пороги подобраны так, чтобы на карте 128x128 встречались все четыре биома
// крупными пятнами, а границы шли по уровню гладкого поля.
SiteBiome classify_biome(double field) noexcept {
  if (field < 0.40) {
    return SiteBiome::Barren;
  }
  if (field < 0.57) {
    return SiteBiome::Grassland;
  }
  if (field < 0.74) {
    return SiteBiome::Forest;
  }
  return SiteBiome::Wetland;
}

int biome_water_offset(SiteBiome biome) noexcept {
  switch (biome) {
  case SiteBiome::Grassland:
    return 0;
  case SiteBiome::Forest:
    return -1;
  case SiteBiome::Wetland:
    return 3;
  case SiteBiome::Barren:
    return -3;
  case SiteBiome::Count:
    break;
  }
  return 0;
}

double biome_tree_multiplier(SiteBiome biome) noexcept {
  switch (biome) {
  case SiteBiome::Grassland:
    return 1.0;
  case SiteBiome::Forest:
    return 2.4;
  case SiteBiome::Wetland:
    return 0.5;
  case SiteBiome::Barren:
    return 0.1;
  case SiteBiome::Count:
    break;
  }
  return 1.0;
}

double biome_rock_multiplier(SiteBiome biome) noexcept {
  switch (biome) {
  case SiteBiome::Grassland:
    return 1.0;
  case SiteBiome::Forest:
    return 0.8;
  case SiteBiome::Wetland:
    return 1.2;
  case SiteBiome::Barren:
    return 3.0;
  case SiteBiome::Count:
    break;
  }
  return 1.0;
}

ColumnInfo compute_column(const SiteParams& params, const SiteConfig& config, int x,
                          int y) noexcept {
  ColumnInfo out;
  const int sz = static_cast<int>(params.size.z);
  if (sz <= 0) {
    return out;
  }

  const int base = static_cast<int>(site_surface_z(params));
  const double hx = static_cast<double>(x) * config.terrain_frequency;
  const double hy = static_cast<double>(y) * config.terrain_frequency;
  const double height_field = fbm2(params.seed, kSaltHeightBroad, kSaltHeightDetail, hx, hy);
  const int amplitude = std::max(0, config.terrain_amplitude);
  const int offset =
      static_cast<int>(std::lround((height_field - 0.5) * 2.0 * static_cast<double>(amplitude)));
  out.surface = std::clamp(base + offset, 0, sz - 1);

  const double bx = static_cast<double>(x) * config.biome_frequency;
  const double by = static_cast<double>(y) * config.biome_frequency;
  out.biome = classify_biome(fbm2(params.seed, kSaltBiomeBroad, kSaltBiomeDetail, bx, by));

  int water = static_cast<int>(site_water_table_z(params, config));
  if (water >= 0 && out.surface > 0 && config.water_table_depth > 0) {
    // Зеркало воды задаётся мощностью пористых слоёв от поверхности колонки,
    // а не абсолютной высотой: иначе на поднятии пустоши вода уходила бы в
    // сухой гранит. Офсет биома сдвигает глубину (болото мельче, пустошь
    // глубже), но вода всегда остаётся в песчанике/известняке.
    const int porous_bottom = std::max(1, config.soil_depth) + std::max(1, config.sandstone_depth) +
                              std::max(0, config.limestone_depth);
    int water_depth = config.water_table_depth - biome_water_offset(out.biome);
    water_depth = std::clamp(water_depth, 1, std::max(1, porous_bottom));
    water = out.surface - water_depth;
    if (water < 0) {
      out.water_table = -1;
    } else {
      out.water_table = std::min(water, out.surface - 1);
    }
  } else {
    out.water_table = -1;
  }
  return out;
}

// --- слои ------------------------------------------------------------------

struct Layer {
  SiteTile tile = SiteTile::Stone;
  SiteMaterial material = SiteMaterial::Sandstone;
};

Layer subsurface_layer(int depth, const SiteConfig& config, std::uint64_t seed, int x, int y,
                       int z) noexcept {
  const int soil_end = std::max(1, config.soil_depth);
  const int sand_end = soil_end + std::max(1, config.sandstone_depth);
  const int lime_end = sand_end + std::max(0, config.limestone_depth);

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

Layer surface_layer(SiteBiome biome, std::uint64_t seed, int x, int y, int z) noexcept {
  const double roll = hash_unit(seed, kSaltSurface, x, y, z);
  switch (biome) {
  case SiteBiome::Grassland:
    if (roll < 0.85) {
      return {SiteTile::Grass, SiteMaterial::Soil};
    }
    return {SiteTile::Soil, SiteMaterial::Loam};
  case SiteBiome::Forest:
    if (roll < 0.75) {
      return {SiteTile::Grass, SiteMaterial::Loam};
    }
    return {SiteTile::Soil, SiteMaterial::Loam};
  case SiteBiome::Wetland:
    if (roll < 0.20) {
      return {SiteTile::Grass, SiteMaterial::Clay};
    }
    return {SiteTile::Soil, SiteMaterial::Clay};
  case SiteBiome::Barren:
    if (roll < 0.10) {
      return {SiteTile::Soil, SiteMaterial::Loam};
    }
    return {SiteTile::Soil, SiteMaterial::Sand};
  case SiteBiome::Count:
    break;
  }
  return {SiteTile::Grass, SiteMaterial::Soil};
}

std::uint16_t material_id(SiteMaterial material) noexcept {
  return static_cast<std::uint16_t>(material);
}

std::uint8_t tile_type(SiteTile type) noexcept {
  return static_cast<std::uint8_t>(type);
}

void clear_fluids(Tile& tile) noexcept {
  tile.liquid = 0;
  tile.liquid_level = 0;
  tile.gas = 0;
  tile.gas_conc = 0;
}

// --- пещеры: разреженная сетка + трилинейная интерполяция -------------------

// Для крупного участка поле пещер считается на сетке с шагом step (каждый
// узел — 16 хешей), а между узлами интерполируется. Число хешей падает в
// step^3 раз, поэтому 256x256x192 остаётся в бюджете Debug. При step == 1
// выборка точная (узел совпадает с тайлом), так что малые тестовые миры
// сохраняют прежнюю детализацию.
class CaveField {
public:
  CaveField(std::uint64_t seed, int sx, int sy, int sz, int step) noexcept
      : seed_(seed), step_(std::max(1, step)), gx_((sx - 1) / step_ + 2), gy_((sy - 1) / step_ + 2),
        gz_((sz - 1) / step_ + 2),
        data_(static_cast<std::size_t>(gx_) * static_cast<std::size_t>(gy_) *
              static_cast<std::size_t>(gz_)) {
    for (int k = 0; k < gz_; ++k) {
      for (int j = 0; j < gy_; ++j) {
        for (int i = 0; i < gx_; ++i) {
          data_[index(i, j, k)] =
              cave_field(seed_, static_cast<double>(i * step_), static_cast<double>(j * step_),
                         static_cast<double>(k * step_));
        }
      }
    }
  }

  double at(int x, int y, int z) const noexcept {
    const int ix = x / step_;
    const int iy = y / step_;
    const int iz = z / step_;
    const double tx = static_cast<double>(x - ix * step_) / static_cast<double>(step_);
    const double ty = static_cast<double>(y - iy * step_) / static_cast<double>(step_);
    const double tz = static_cast<double>(z - iz * step_) / static_cast<double>(step_);

    const double c000 = data_[index(ix, iy, iz)];
    const double c100 = data_[index(ix + 1, iy, iz)];
    const double c010 = data_[index(ix, iy + 1, iz)];
    const double c110 = data_[index(ix + 1, iy + 1, iz)];
    const double c001 = data_[index(ix, iy, iz + 1)];
    const double c101 = data_[index(ix + 1, iy, iz + 1)];
    const double c011 = data_[index(ix, iy + 1, iz + 1)];
    const double c111 = data_[index(ix + 1, iy + 1, iz + 1)];

    const double x00 = lerp(c000, c100, tx);
    const double x10 = lerp(c010, c110, tx);
    const double x01 = lerp(c001, c101, tx);
    const double x11 = lerp(c011, c111, tx);
    return lerp(lerp(x00, x10, ty), lerp(x01, x11, ty), tz);
  }

private:
  std::size_t index(int i, int j, int k) const noexcept {
    return (static_cast<std::size_t>(k) * static_cast<std::size_t>(gy_) +
            static_cast<std::size_t>(j)) *
               static_cast<std::size_t>(gx_) +
           static_cast<std::size_t>(i);
  }

  std::uint64_t seed_ = 0;
  int step_ = 1;
  int gx_ = 0;
  int gy_ = 0;
  int gz_ = 0;
  std::vector<double> data_;
};

// --- рудные жилы -----------------------------------------------------------

SiteMaterial preferred_ore(SiteBiome biome) noexcept {
  switch (biome) {
  case SiteBiome::Grassland:
    return SiteMaterial::CopperOre;
  case SiteBiome::Forest:
    return SiteMaterial::Coal;
  case SiteBiome::Wetland:
    return SiteMaterial::Coal;
  case SiteBiome::Barren:
    return SiteMaterial::IronOre;
  case SiteBiome::Count:
    break;
  }
  return SiteMaterial::IronOre;
}

// Глубинный пояс руды: уголь ближе к поверхности, медь в середине, железо в
// известняке/граните. Границы расширяются вместе с мощностью слоёв.
void ore_depth_band(SiteMaterial ore, const SiteConfig& config, int& min_depth,
                    int& max_depth) noexcept {
  const int soil = std::max(1, config.soil_depth);
  const int sand_end = soil + std::max(1, config.sandstone_depth);
  const int lime_end = sand_end + std::max(0, config.limestone_depth);
  switch (ore) {
  case SiteMaterial::Coal:
    min_depth = soil + 1;
    max_depth = sand_end;
    break;
  case SiteMaterial::CopperOre:
    min_depth = std::max(soil + 1, sand_end - 1);
    max_depth = lime_end;
    break;
  case SiteMaterial::IronOre:
    min_depth = std::max(soil + 2, lime_end - 1);
    max_depth = lime_end + std::max(2, config.limestone_depth);
    break;
  default:
    min_depth = soil + 1;
    max_depth = lime_end;
    break;
  }
}

// Ставит эллипсоид жилы в камень. Существующие руды не перезаписываются, а
// пещеры/поверхность/почва остаются нетронутыми: руда живёт только в
// коренной породе ниже поверхности. Возвращает true, если хоть один тайл
// записан.
bool stamp_vein(World& world, Vec3i center, int radius, SiteMaterial ore,
                const std::vector<int>& heights, int sx) noexcept {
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
        if (!world.in_bounds(p)) {
          continue;
        }
        const std::size_t column = static_cast<std::size_t>(p.y) * static_cast<std::size_t>(sx) +
                                   static_cast<std::size_t>(p.x);
        if (p.z >= heights[column]) {
          continue;
        }
        Tile& tile = world.at(p);
        if (static_cast<SiteTile>(tile.type) != SiteTile::Stone || tile.liquid != 0) {
          continue;
        }
        tile.type = tile_type(SiteTile::Ore);
        tile.material = material_id(ore);
        clear_fluids(tile);
        wrote = true;
      }
    }
  }
  return wrote;
}

bool try_place_ore(World& world, int x, int y, int surface, int min_depth, int max_depth,
                   SiteMaterial ore) noexcept {
  if (surface <= 1) {
    return false;
  }
  const int max_allowed = surface - 1;
  const int lo = std::min(min_depth, max_allowed);
  const int hi = std::min(max_depth, max_allowed);
  if (hi < lo) {
    return false;
  }
  for (int depth = lo; depth <= hi; ++depth) {
    const int z = surface - depth;
    if (z <= 0) {
      continue;
    }
    const Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                  static_cast<std::int16_t>(z)};
    Tile& tile = world.at(p);
    if (static_cast<SiteTile>(tile.type) != SiteTile::Stone || tile.liquid != 0) {
      continue;
    }
    tile.type = tile_type(SiteTile::Ore);
    tile.material = material_id(ore);
    clear_fluids(tile);
    return true;
  }
  return false;
}

// Гарантирует присутствие руды, если все жилы попали в пещеры/пустоту.
// `cells` ограничивает поиск колонками одного биома; nullptr — вся карта.
bool place_ore_fallback(World& world, const std::vector<int>& heights, const SiteConfig& config,
                        SiteMaterial ore, const std::vector<std::int32_t>* cells,
                        const std::vector<std::uint8_t>& biomes, int biome_filter, int sx,
                        int sy) noexcept {
  int min_depth = 0;
  int max_depth = 0;
  ore_depth_band(ore, config, min_depth, max_depth);

  const auto attempt = [&](std::int32_t value) {
    const std::size_t column = static_cast<std::size_t>(value);
    if (biome_filter >= 0 && static_cast<int>(biomes[column]) != biome_filter) {
      return false;
    }
    const int x = static_cast<int>(value) % sx;
    const int y = static_cast<int>(value) / sx;
    return try_place_ore(world, x, y, heights[column], min_depth, max_depth, ore);
  };

  if (cells != nullptr) {
    for (const std::int32_t value : *cells) {
      if (attempt(value)) {
        return true;
      }
    }
    return false;
  }

  for (int y = 0; y < sy; ++y) {
    for (int x = 0; x < sx; ++x) {
      if (attempt(static_cast<std::int32_t>(y) * sx + x)) {
        return true;
      }
    }
  }
  return false;
}

// --- поверхность -----------------------------------------------------------

void decorate_surface(World& world, const SiteParams& params, const SiteConfig& config,
                      const std::vector<int>& heights,
                      const std::vector<std::uint8_t>& biomes) noexcept {
  const std::uint64_t seed = params.seed;
  const int sx = static_cast<int>(params.size.x);
  const int sy = static_cast<int>(params.size.y);
  const int sz = static_cast<int>(params.size.z);

  for (int y = 0; y < sy; ++y) {
    for (int x = 0; x < sx; ++x) {
      const std::size_t column =
          static_cast<std::size_t>(y) * static_cast<std::size_t>(sx) + static_cast<std::size_t>(x);
      const int surface = heights[column];
      if (surface < 0 || surface + 1 >= sz) {
        continue;
      }

      const SiteBiome biome = static_cast<SiteBiome>(biomes[column]);
      const Vec3i surface_pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                              static_cast<std::int16_t>(surface)};
      const SiteTile surface_type = static_cast<SiteTile>(world.at(surface_pos).type);
      if (surface_type != SiteTile::Grass && surface_type != SiteTile::Soil) {
        continue;
      }

      const double tree_chance =
          std::clamp(config.tree_chance * biome_tree_multiplier(biome), 0.0, 1.0);
      const double rock_chance =
          std::clamp(config.rock_chance * biome_rock_multiplier(biome), 0.0, 1.0);
      const double roll = hash_unit(seed, kSaltDecor, x, y, surface);

      if (roll < tree_chance) {
        const int max_height =
            biome == SiteBiome::Forest ? 4 : (biome == SiteBiome::Wetland ? 2 : 3);
        const double h_roll = hash_unit(seed, kSaltTreeHeight, x, y, surface);
        const int height = 1 + static_cast<int>(h_roll * static_cast<double>(max_height));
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
      } else if (roll < tree_chance + rock_chance) {
        const int z = surface + 1;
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
    config.terrain_amplitude = std::clamp(surface / 24, 1, 8);
  }
  config.terrain_amplitude = std::max(0, config.terrain_amplitude);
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

SiteColumn site_column(const SiteParams& params, const SiteConfig& config, int x, int y) noexcept {
  const ColumnInfo info = compute_column(params, config, x, y);
  SiteColumn out;
  out.surface_z = static_cast<std::int16_t>(info.surface);
  out.water_table_z = static_cast<std::int16_t>(info.water_table);
  out.biome = info.biome;
  return out;
}

const char* site_biome_name(SiteBiome biome) noexcept {
  switch (biome) {
  case SiteBiome::Grassland:
    return "grassland";
  case SiteBiome::Forest:
    return "forest";
  case SiteBiome::Wetland:
    return "wetland";
  case SiteBiome::Barren:
    return "barren";
  case SiteBiome::Count:
    break;
  }
  return "unknown";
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
  const int sx = static_cast<int>(size.x);
  const int sy = static_cast<int>(size.y);
  const int sz = static_cast<int>(size.z);
  const int soil_depth = std::max(1, config_.soil_depth);
  const std::uint64_t seed = params_.seed;
  const std::size_t column_count = static_cast<std::size_t>(sx) * static_cast<std::size_t>(sy);

  // --- колонки: высота, биом, вода ---------------------------------------
  std::vector<int> heights(column_count, 0);
  std::vector<std::uint8_t> biomes(column_count, 0);
  std::vector<int> waters(column_count, -1);
  std::vector<std::vector<std::int32_t>> biome_cells(static_cast<std::size_t>(SiteBiome::Count));

  for (int y = 0; y < sy; ++y) {
    for (int x = 0; x < sx; ++x) {
      const std::size_t column =
          static_cast<std::size_t>(y) * static_cast<std::size_t>(sx) + static_cast<std::size_t>(x);
      const ColumnInfo info = compute_column(params_, config_, x, y);
      heights[column] = info.surface;
      waters[column] = info.water_table;
      const std::uint8_t biome = static_cast<std::uint8_t>(info.biome);
      biomes[column] = biome;
      biome_cells[static_cast<std::size_t>(biome)].push_back(static_cast<std::int32_t>(column));
    }
  }

  // --- шаг сетки пещер -----------------------------------------------------
  int cave_step = config_.cave_sample_step;
  if (cave_step <= 0) {
    const std::uint64_t volume = static_cast<std::uint64_t>(sx) * static_cast<std::uint64_t>(sy) *
                                 static_cast<std::uint64_t>(sz);
    if (volume > 4000000ull) {
      cave_step = 4;
    } else if (volume > 500000ull) {
      cave_step = 2;
    } else {
      cave_step = 1;
    }
  }
  cave_step = std::clamp(cave_step, 1, 16);
  const CaveField caves(seed, sx, sy, sz, cave_step);

  // --- слои, пещеры, водоносный горизонт ----------------------------------
  for (int z = 0; z < sz; ++z) {
    for (int y = 0; y < sy; ++y) {
      for (int x = 0; x < sx; ++x) {
        const std::size_t column = static_cast<std::size_t>(y) * static_cast<std::size_t>(sx) +
                                   static_cast<std::size_t>(x);
        const int surface = heights[column];
        const Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                      static_cast<std::int16_t>(z)};
        Tile tile{};

        if (z > surface) {
          tile.type = tile_type(SiteTile::Air);
        } else if (z == surface) {
          const SiteBiome biome = static_cast<SiteBiome>(biomes[column]);
          const Layer layer = surface_layer(biome, seed, x, y, z);
          tile.type = tile_type(layer.tile);
          tile.material = material_id(layer.material);
        } else {
          const int depth = surface - z;
          const Layer layer = subsurface_layer(depth, config_, seed, x, y, z);
          const bool cave =
              z > 0 && z < surface - soil_depth && caves.at(x, y, z) > config_.cave_threshold;

          if (cave) {
            tile.type = tile_type(SiteTile::Cave);
            tile.material = material_id(SiteMaterial::None);
          } else {
            tile.type = tile_type(layer.tile);
            tile.material = material_id(layer.material);
          }

          const int water = waters[column];
          if (water >= 0 && z <= water) {
            if (cave) {
              tile.liquid = kSiteFluidWater;
              tile.liquid_level = 7; // подземный водоём
            } else if (layer.material != SiteMaterial::Granite) {
              tile.liquid = kSiteFluidWater;
              int level = 2 + (water - z) / 4;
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

  bool seen_iron = false;
  bool seen_copper = false;
  bool seen_coal = false;

  const auto mark_seen = [&](SiteMaterial ore) {
    if (ore == SiteMaterial::IronOre) {
      seen_iron = true;
    } else if (ore == SiteMaterial::CopperOre) {
      seen_copper = true;
    } else if (ore == SiteMaterial::Coal) {
      seen_coal = true;
    }
  };

  // Одна гарантированная жила на каждый присутствующий биом: так руда
  // распределена по биомам, а не только по глубине.
  const int biome_total = static_cast<int>(SiteBiome::Count);
  for (int b = 0; b < biome_total; ++b) {
    const std::vector<std::int32_t>& cells = biome_cells[static_cast<std::size_t>(b)];
    if (cells.empty()) {
      continue;
    }
    const std::size_t pick =
        std::min(static_cast<std::size_t>(hash_unit(seed, kSaltOreBiome, b, 1, 2) *
                                          static_cast<double>(cells.size())),
                 cells.size() - 1);
    const int column = static_cast<int>(cells[pick]);
    const int x = column % sx;
    const int y = column / sx;
    const int surface = heights[static_cast<std::size_t>(column)];
    if (surface <= 1) {
      continue;
    }

    const SiteBiome biome = static_cast<SiteBiome>(b);
    const SiteMaterial ore = preferred_ore(biome);
    int min_depth = 0;
    int max_depth = 0;
    ore_depth_band(ore, config_, min_depth, max_depth);
    const int max_allowed = surface - 1;
    min_depth = std::min(min_depth, max_allowed);
    max_depth = std::min(std::max(max_depth, min_depth), max_allowed);
    const double depth_roll = hash_unit(seed, kSaltOreDepth, b, 3, 5);
    int depth =
        min_depth + static_cast<int>(depth_roll * static_cast<double>(max_depth - min_depth + 1));
    depth = std::clamp(depth, 1, max_allowed);
    const int radius = 2 + static_cast<int>(hash_unit(seed, kSaltOreRadius, b, 4, 6) * 2.0);
    const int z = surface - depth;

    bool wrote = stamp_vein(world,
                            Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                                  static_cast<std::int16_t>(z)},
                            radius, ore, heights, sx);
    if (!wrote) {
      wrote = place_ore_fallback(world, heights, config_, ore, &cells, biomes, b, sx, sy);
    }
    if (wrote) {
      mark_seen(ore);
    }
  }

  for (int i = 0; i < vein_count; ++i) {
    const double rx = hash_unit(seed, kSaltOreCenter, i, 1, 7);
    const double ry = hash_unit(seed, kSaltOreCenter, i, 2, 11);
    const double rz = hash_unit(seed, kSaltOreCenter, i, 3, 13);
    const double rr = hash_unit(seed, kSaltOreRadius, i, 5, 17);
    const double rk = hash_unit(seed, kSaltOreKind, i, 7, 19);

    const int x = std::clamp(static_cast<int>(rx * static_cast<double>(sx)), 0, sx - 1);
    const int y = std::clamp(static_cast<int>(ry * static_cast<double>(sy)), 0, sy - 1);
    const std::size_t column =
        static_cast<std::size_t>(y) * static_cast<std::size_t>(sx) + static_cast<std::size_t>(x);
    const int surface = heights[column];
    if (surface <= 1) {
      continue;
    }

    const SiteBiome biome = static_cast<SiteBiome>(biomes[column]);
    SiteMaterial ore = preferred_ore(biome);
    if (rk >= 0.55) {
      const int kind = static_cast<int>((rk - 0.55) / 0.45 * 3.0);
      if (kind == 0) {
        ore = SiteMaterial::IronOre;
      } else if (kind == 1) {
        ore = SiteMaterial::CopperOre;
      } else {
        ore = SiteMaterial::Coal;
      }
    }

    int min_depth = 0;
    int max_depth = 0;
    ore_depth_band(ore, config_, min_depth, max_depth);
    const int max_allowed = surface - 1;
    min_depth = std::min(min_depth, max_allowed);
    max_depth = std::min(std::max(max_depth, min_depth), max_allowed);
    int depth = min_depth + static_cast<int>(rz * static_cast<double>(max_depth - min_depth + 1));
    depth = std::clamp(depth, 1, max_allowed);
    const int radius = 2 + static_cast<int>(rr * 2.0);
    const int z = surface - depth;

    if (stamp_vein(world,
                   Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                         static_cast<std::int16_t>(z)},
                   radius, ore, heights, sx)) {
      mark_seen(ore);
    }
  }

  if (!seen_iron) {
    place_ore_fallback(world, heights, config_, SiteMaterial::IronOre, nullptr, biomes, -1, sx, sy);
  }
  if (!seen_copper) {
    place_ore_fallback(world, heights, config_, SiteMaterial::CopperOre, nullptr, biomes, -1, sx,
                       sy);
  }
  if (!seen_coal) {
    place_ore_fallback(world, heights, config_, SiteMaterial::Coal, nullptr, biomes, -1, sx, sy);
  }

  // --- деревья и камни на поверхности -------------------------------------
  decorate_surface(world, params_, config_, heights, biomes);
}

void generate_site(World& world, const SiteParams& params) {
  SiteGenerator(params).generate(world);
}

void generate_site(World& world, const SiteParams& params, const SiteConfig& config) {
  SiteGenerator(params, config).generate(world);
}

} // namespace nd
