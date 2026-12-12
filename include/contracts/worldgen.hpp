#pragma once

// ---------------------------------------------------------------------------
// contracts/worldgen.hpp
// Stability: PROVISIONAL (docs/CONTRACTS.md §1.1). Non-breaking changes do not
// force a task restart; the zone must be rebuilt.
//
// Generates the global map, lite history and the local site. worldgen never
// depends on sim or combat.
// ---------------------------------------------------------------------------

#include <cstdint>
#include <vector>

#include "contracts/core.hpp"

namespace nd {

// Local site parameters. Defaults match docs/SPEC.md §2.2.
struct SiteParams {
  Vec3i size{};                  // 256x256x192 by default
  std::uint64_t seed = 0;
  std::int16_t surface_z = 160;  // z of the walkable surface
  std::uint32_t region_cell = 0; // global-map cell index this site belongs to
};

// One cell of the global map (~1 km²). Owned by WorldMap::cells.
struct WorldCell {
  std::uint8_t biome = 0;
  std::uint16_t elevation_m = 0;      // metres above sea level
  std::uint16_t moisture = 0;         // 0..1000, relative
  std::uint16_t temperature_dk = 0;   // deci-kelvin
  FactionId faction = 0;              // owner, 0 = unclaimed
  std::uint32_t site_flags = 0;       // settlements/roads/ruins bits
};

struct WorldMap {
  std::int32_t width = 0;   // 1024 by default
  std::int32_t height = 0;  // 1024 by default
  std::vector<WorldCell> cells;  // width * height, row-major
};

// One entry of the lite history (year-granular).
struct HistoryEvent {
  std::uint32_t year = 0;
  std::uint16_t kind = 0;
  FactionId a = 0;
  FactionId b = 0;      // 0 when the event has a single actor
  std::uint32_t site = 0;
  std::uint32_t payload = 0;
};

}  // namespace nd
