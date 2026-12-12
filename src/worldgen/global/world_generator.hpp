#pragma once

// ---------------------------------------------------------------------------
// src/worldgen/global/world_generator.hpp — глобальная карта (M3-GLOBAL-01).
//
// Зона: src/worldgen/global/** (AGENTS.md §2). Контракт — только
// include/contracts/worldgen.hpp (WorldMap/WorldCell); он не меняется.
//
// Генератор детерминирован: всё состояние выводится из WorldGenConfig::seed,
// порядок обхода фиксирован, хеш-таблицы с неопределённым порядком не
// используются. Один и тот же seed + size дают побайтно одинаковый результат.
//
// Слои карты:
//   * elevation_m — value/fBm шум + островная маска (0 = море, 1..2600 м);
//   * temperature_dk — широта + высотный градиент (-6.5 K/км);
//   * moisture — отдельный fBm (0..1000) с увлажнением у рек;
//   * biome — классификация по temperature/moisture/elevation;
//   * реки — русла по стоку (priority-flood -> аккумуляция -> пути к стоку);
//   * дороги — MST между сайтами + линия Брезенхема;
//   * сайты — по пригодности биома/рельефа, с минимальной дистанцией;
//   * фракции — 7 заглушек, владение клетками по ближайшему центру.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/worldgen.hpp"

namespace nd {

// Значения stored в WorldCell::biome. 0..Count-1 — валидный диапазон.
enum class Biome : std::uint8_t {
  Ocean = 0,
  Beach = 1,
  Desert = 2,
  Grassland = 3,
  Shrubland = 4,
  Forest = 5,
  Rainforest = 6,
  Savanna = 7,
  Taiga = 8,
  Tundra = 9,
  Snow = 10,
  Mountain = 11,
  Swamp = 12,
  Count = 13,
};

// Биты WorldCell::site_flags. Совпадают с документированным смыслом
// контракта (поселения/дороги/руины). Реки хранятся отдельным river_mask,
// чтобы не расширять семантику site_flags.
inline constexpr std::uint32_t kCellFlagSettlement = 1u << 0;
inline constexpr std::uint32_t kCellFlagRoad = 1u << 1;
inline constexpr std::uint32_t kCellFlagRuins = 1u << 2;

inline constexpr std::int32_t kDefaultWorldSize = 1024;
inline constexpr std::int32_t kMaxWorldSize = 2048;
inline constexpr std::uint32_t kDefaultSiteCount = 800;
inline constexpr std::uint32_t kFactionCount = 7;

// Диапазоны, которые гарантирует генератор (тесты проверяют их напрямую).
inline constexpr std::uint16_t kMaxElevationM = 2600;
inline constexpr std::uint16_t kMinMapTemperatureDk = 2200;
inline constexpr std::uint16_t kMaxMapTemperatureDk = 3300;
inline constexpr std::uint16_t kMaxMoisture = 1000;

// Фракция-заглушка. Полноценная политика/история — следующие этапы.
struct Faction {
  FactionId id = 0; // 1..kFactionCount, 0 = «нет»
  std::int32_t seat_x = 0;
  std::int32_t seat_y = 0;
  std::uint8_t archetype = 0; // 1..20, заглушка архетипа
};

// Один сайт (поселение/руина) на глобальной карте.
struct Site {
  std::uint32_t id = 0;
  std::int32_t x = 0;
  std::int32_t y = 0;
  FactionId faction = 0;
  std::uint16_t elevation_m = 0;
  std::uint8_t biome = 0;
  std::uint32_t suitability = 0;
};

// Дорога между двумя сайтами. cells — индексы WorldMap::cells (row-major).
struct Road {
  std::uint32_t from_site = 0;
  std::uint32_t to_site = 0;
  std::vector<std::uint32_t> cells;
};

// Река: путь от истока к устью. cells — индексы WorldMap::cells.
struct River {
  std::uint32_t source_cell = 0;
  std::uint32_t mouth_cell = 0;
  std::uint32_t length = 0;
  bool reaches_sea = false;  // устье в клетке с elevation_m == 0
  bool reaches_edge = false; // устье на кромке карты
  std::vector<std::uint32_t> cells;
};

struct WorldGenConfig {
  std::int32_t size = kDefaultWorldSize; // N x N; 1024 по умолчанию, 2048 max
  std::uint64_t seed = 0;
  std::uint32_t site_target = 0; // 0 = автоматически по площади
};

// Результат генерации: карта (контракт) + слои, для которых в WorldCell нет
// отдельного поля (реки), и производные объекты (сайты/дороги/фракции).
struct GeneratedWorld {
  WorldMap map;
  std::vector<std::uint8_t> river_mask; // width * height, 1 = русло реки
  std::vector<River> rivers;
  std::vector<Road> roads;
  std::vector<Site> sites;
  std::vector<Faction> factions;

  const WorldCell* cell(std::int32_t x, std::int32_t y) const noexcept {
    if (x < 0 || y < 0 || x >= map.width || y >= map.height) {
      return nullptr;
    }
    const std::size_t index = static_cast<std::size_t>(y) * static_cast<std::size_t>(map.width) +
                              static_cast<std::size_t>(x);
    return index < map.cells.size() ? &map.cells[index] : nullptr;
  }

  WorldCell* cell(std::int32_t x, std::int32_t y) noexcept {
    if (x < 0 || y < 0 || x >= map.width || y >= map.height) {
      return nullptr;
    }
    const std::size_t index = static_cast<std::size_t>(y) * static_cast<std::size_t>(map.width) +
                              static_cast<std::size_t>(x);
    return index < map.cells.size() ? &map.cells[index] : nullptr;
  }

  bool is_river(std::int32_t x, std::int32_t y) const noexcept {
    if (x < 0 || y < 0 || x >= map.width || y >= map.height) {
      return false;
    }
    const std::size_t index = static_cast<std::size_t>(y) * static_cast<std::size_t>(map.width) +
                              static_cast<std::size_t>(x);
    return index < river_mask.size() && river_mask[index] != 0;
  }
};

// Генератор глобальной карты. Класс без состояния между вызовами: generate()
// можно звать сколько угодно раз, результат зависит только от config().
class WorldGenerator {
public:
  explicit WorldGenerator(WorldGenConfig config = {});

  const WorldGenConfig& config() const noexcept {
    return config_;
  }

  GeneratedWorld generate() const;

private:
  WorldGenConfig config_;
};

// Количество сайтов по умолчанию: 800 на 1024^2, масштабируется по площади.
[[nodiscard]] std::uint32_t default_site_count(std::int32_t size) noexcept;

// Имя биома для отладки/отчётов. Неизвестное значение -> "unknown".
[[nodiscard]] const char* biome_name(std::uint8_t biome) noexcept;

// Море/озеро: elevation_m == 0 (реки в elevation не входят).
[[nodiscard]] bool is_water(const WorldCell& cell) noexcept;

} // namespace nd
