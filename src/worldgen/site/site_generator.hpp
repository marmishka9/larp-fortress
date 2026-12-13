#pragma once

// ---------------------------------------------------------------------------
// src/worldgen/site/site_generator.hpp — генерация локального участка
// (задача M3-GEN-01).
//
// Зона: src/worldgen/site/** (AGENTS.md §2).
//
// Генератор заполняет переданный `World` детерминированно по `SiteParams::seed`:
//   * биомы участка — крупные связные пятна по гладкому 2D-шуму (равнина,
//     лес, болото, пустошь); граница проходит по порогам поля, поэтому
//     шахматной «каши» из соседних биомов нет;
//   * слои: почва/суглинок -> песчаник -> известняк -> гранит; материал
//     поверхности зависит от биома;
//   * рельеф — плавные подъёмы/спуски вокруг surface_z (амплитуда в
//     SiteConfig, 0 = ровная поверхность), над ним воздух;
//   * пещеры — сглаженный 3D value-noise, вырезает пустоты в камне; для
//     крупных участков поле считается на разреженной сетке и интерполируется,
//     чтобы 256x256x192 укладывался в бюджет Debug;
//   * водоносный горизонт — вода в порах ниже water table; болото поднимает
//     зеркало, пустошь опускает (гранит сухой);
//   * рудные жилы — железо/медь/уголь, эллипсоиды в камне; тип и глубина
//     зависят от биома (уголь выше, железо глубже) и глубинного пояса;
//   * деревья и камни — только над поверхностью (деревья не уходят в грунт),
//     плотность зависит от биома.
//
// Контракты (`include/contracts/**`) не меняются: `SiteParams`, `World`,
// `Tile` берутся как есть. Идентификаторы `Tile::type`/`Tile::material` пока
// локальные для worldgen, потому что реестр материалов ещё не заморожен;
// значения стабильны и документированы перечислениями ниже. Когда появится
// общий реестр, это станет его подмножеством.
//
// Детерминизм: только целочисленный хеш/std::floor и double-арифметика без
// состояния и без обращений к системному времени. Один и тот же seed даёт
// побайтово одинаковые тайлы; разные seed — разные пещеры/жилы/деревья.
// ---------------------------------------------------------------------------

#include <cstdint>

#include "contracts/core.hpp"
#include "contracts/world.hpp"
#include "contracts/worldgen.hpp"

namespace nd {

// Значения Tile::type, которые пишет генератор участка.
enum class SiteTile : std::uint8_t {
  Empty = 0, // не тронутый тайл (не используется генератором)
  Air = 1,   // воздух над поверхностью
  Grass = 2, // поверхность с травой
  Soil = 3,  // почва/суглинок
  Stone = 4, // коренная порода (песчаник/известняк/гранит)
  Ore = 5,   // рудная жила
  Cave = 6,  // вырезанная пещера
  Tree = 7,  // ствол дерева над поверхностью
  Rock = 8,  // валун/камень на поверхности
};

// Значения Tile::material, которые пишет генератор участка.
enum class SiteMaterial : std::uint16_t {
  None = 0,
  Soil = 1,      // почва
  Loam = 2,      // суглинок
  Sandstone = 3, // песчаник
  Limestone = 4, // известняк
  Granite = 5,   // гранит
  IronOre = 6,   // железо
  CopperOre = 7, // медь
  Coal = 8,      // уголь
  Wood = 9,      // древесина ствола
  Rock = 10,     // валун
  Sand = 11,     // песок пустоши
  Clay = 12,     // глина болота
};

// Биом поверхности участка. Классификация — крупные связные пятна по
// гладкому 2D-полю (см. site_column); значения стабильны для тестов/рендера.
enum class SiteBiome : std::uint8_t {
  Grassland = 0, // равнина: трава/почва, умеренные деревья
  Forest = 1,    // лес: густая растительность, уголь
  Wetland = 2,   // болото: глина, высокое зеркало воды
  Barren = 3,    // пустошь: песок, много камней, железо
  Count = 4,
};

// FluidId воды в worldgen (контракт только резервирует 0 = none).
inline constexpr std::uint8_t kSiteFluidWater = 1;

// Настройки генерации сверх зафиксированных SiteParams. Значения по умолчанию
// зависят от высоты поверхности, поэтому их считает default_site_config().
struct SiteConfig {
  int soil_depth = 4;               // мощность почвы/суглинка под поверхностью
  int sandstone_depth = 8;          // мощность песчаника ниже почвы
  int limestone_depth = 12;         // мощность известняка ниже песчаника
  int water_table_depth = 16;       // глубина зеркала воды от поверхности
  double cave_threshold = 0.62;     // порог noise в [0,1]: выше — пещера
  double tree_chance = 0.06;        // доля колонок поверхности с деревом
  double rock_chance = 0.04;        // доля колонок поверхности с валуном
  int min_ore_veins = 3;            // минимум жил (железо/медь/уголь)
  int tiles_per_ore_vein = 200000;  // +1 жила на столько тайлов объёма
  int terrain_amplitude = 0;        // ± тайлов к surface_z; 0 = ровно
  double terrain_frequency = 0.045; // частота 2D-поля рельефа (1/тайл)
  double biome_frequency = 0.030;   // частота 2D-поля биомов (1/тайл)
  int cave_sample_step = 0;         // шаг сетки пещер; 0 = авто по объёму
};

// Детерминированный генератор участка. Один экземпляр — один участок.
class SiteGenerator {
public:
  explicit SiteGenerator(SiteParams params);
  SiteGenerator(SiteParams params, SiteConfig config);

  // Заполняет `world` целиком. Выставляет world.size = params.size и пишет
  // только тайлы в границах [0, size); координаты вне границ не трогаются.
  void generate(World& world) const;

  const SiteParams& params() const noexcept {
    return params_;
  }
  const SiteConfig& config() const noexcept {
    return config_;
  }

private:
  SiteParams params_;
  SiteConfig config_;
};

// Значение поверхности, зажатое в [0, size.z - 1] (size.z == 0 -> 0).
std::int16_t site_surface_z(const SiteParams& params) noexcept;

// Колонка участка: высота поверхности, биом и верхняя граница воды. Это
// чистая функция от seed/координат; генератор использует те же значения, что
// и тесты/рендер, поэтому рельеф, биомы и вода всегда согласованы.
struct SiteColumn {
  std::int16_t surface_z = 0;
  std::int16_t water_table_z = -1; // -1 = воды в колонке нет
  SiteBiome biome = SiteBiome::Grassland;
};

SiteColumn site_column(const SiteParams& params, const SiteConfig& config, int x, int y) noexcept;
const char* site_biome_name(SiteBiome biome) noexcept;

// Настройки по умолчанию, отмасштабированные от высоты поверхности: глубокий
// участок (192) получает более мощные слои, чем тестовый 32^3.
SiteConfig default_site_config(const SiteParams& params) noexcept;

// Верхняя граница насыщенной зоны (включительно) или -1, если воды нет.
std::int16_t site_water_table_z(const SiteParams& params, const SiteConfig& config) noexcept;

// Удобный свободный вход: generate_site(world, params) использует
// default_site_config(params).
void generate_site(World& world, const SiteParams& params);
void generate_site(World& world, const SiteParams& params, const SiteConfig& config);

// Классификация записанных тайлов для тестов/рендера.
constexpr bool site_tile_is_air(SiteTile t) noexcept {
  return t == SiteTile::Air || t == SiteTile::Cave;
}

constexpr bool site_tile_is_solid(SiteTile t) noexcept {
  return t == SiteTile::Grass || t == SiteTile::Soil || t == SiteTile::Stone ||
         t == SiteTile::Ore || t == SiteTile::Tree || t == SiteTile::Rock;
}

} // namespace nd
