// tests/worldgen/global/test_world_generator.cpp — тесты M3-GLOBAL-01.
//
// Зона: tests/worldgen/global/** (AGENTS.md §2). Покрытие:
//   * детерминизм: один seed -> одинаковый мир, разные seed -> разный;
//   * 128^2 < 200 мс, 1024^2 < 10 с (грубая оценка Debug-сборки);
//   * elevation/moisture/temperature/biome в объявленных диапазонах;
//   * фракции-заглушки: 7 штук, владение только сушей;
//   * реки имеют сток к морю/кромке, клетки пути 8-связны, river_mask заполнен;
//   * сайты не в воде/не на реке, помечены site_flags, ~800 на 1024^2;
//   * дороги: MST даёт |sites|-1 линий, концы совпадают с сайтами.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "world_generator.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

bool same_cell(const nd::WorldCell& a, const nd::WorldCell& b) {
  return a.biome == b.biome && a.elevation_m == b.elevation_m &&
         a.moisture == b.moisture && a.temperature_dk == b.temperature_dk &&
         a.faction == b.faction && a.site_flags == b.site_flags;
}

bool same_world(const nd::GeneratedWorld& a, const nd::GeneratedWorld& b) {
  if (a.map.width != b.map.width || a.map.height != b.map.height ||
      a.map.cells.size() != b.map.cells.size() || a.river_mask != b.river_mask) {
    return false;
  }
  for (std::size_t cell = 0; cell < a.map.cells.size(); ++cell) {
    if (!same_cell(a.map.cells[cell], b.map.cells[cell])) {
      return false;
    }
  }

  if (a.factions.size() != b.factions.size() || a.sites.size() != b.sites.size() ||
      a.roads.size() != b.roads.size() || a.rivers.size() != b.rivers.size()) {
    return false;
  }

  for (std::size_t index = 0; index < a.factions.size(); ++index) {
    const nd::Faction& fa = a.factions[index];
    const nd::Faction& fb = b.factions[index];
    if (fa.id != fb.id || fa.seat_x != fb.seat_x || fa.seat_y != fb.seat_y ||
        fa.archetype != fb.archetype) {
      return false;
    }
  }

  for (std::size_t index = 0; index < a.sites.size(); ++index) {
    const nd::Site& sa = a.sites[index];
    const nd::Site& sb = b.sites[index];
    if (sa.id != sb.id || sa.x != sb.x || sa.y != sb.y || sa.faction != sb.faction ||
        sa.elevation_m != sb.elevation_m || sa.biome != sb.biome ||
        sa.suitability != sb.suitability) {
      return false;
    }
  }

  for (std::size_t index = 0; index < a.roads.size(); ++index) {
    const nd::Road& ra = a.roads[index];
    const nd::Road& rb = b.roads[index];
    if (ra.from_site != rb.from_site || ra.to_site != rb.to_site || ra.cells != rb.cells) {
      return false;
    }
  }

  for (std::size_t index = 0; index < a.rivers.size(); ++index) {
    const nd::River& ra = a.rivers[index];
    const nd::River& rb = b.rivers[index];
    if (ra.source_cell != rb.source_cell || ra.mouth_cell != rb.mouth_cell ||
        ra.length != rb.length || ra.reaches_sea != rb.reaches_sea ||
        ra.reaches_edge != rb.reaches_edge || ra.cells != rb.cells) {
      return false;
    }
  }

  return true;
}

std::uint32_t cell_index(const nd::GeneratedWorld& world, std::int32_t x, std::int32_t y) {
  return static_cast<std::uint32_t>(y * world.map.width + x);
}

std::int32_t cell_x(const nd::GeneratedWorld& world, std::uint32_t cell) {
  return static_cast<std::int32_t>(cell % static_cast<std::uint32_t>(world.map.width));
}

std::int32_t cell_y(const nd::GeneratedWorld& world, std::uint32_t cell) {
  return static_cast<std::int32_t>(cell / static_cast<std::uint32_t>(world.map.width));
}

bool touches_edge(const nd::GeneratedWorld& world, std::int32_t x, std::int32_t y) {
  return x == 0 || y == 0 || x == world.map.width - 1 || y == world.map.height - 1;
}

} // namespace

TEST_CASE("worldgen_global: same seed reproduces the world, different seed diverges",
          "[worldgen_global]") {
  const nd::GeneratedWorld first =
      nd::WorldGenerator(nd::WorldGenConfig{128, 0x5EED1234ull, 0u}).generate();
  const nd::GeneratedWorld second =
      nd::WorldGenerator(nd::WorldGenConfig{128, 0x5EED1234ull, 0u}).generate();
  const nd::GeneratedWorld other =
      nd::WorldGenerator(nd::WorldGenConfig{128, 0x5EED5678ull, 0u}).generate();

  REQUIRE(same_world(first, second));
  REQUIRE_FALSE(same_world(first, other));
}

TEST_CASE("worldgen_global: 128x128 generation stays under 200 ms", "[worldgen_global][perf]") {
  const auto start = std::chrono::steady_clock::now();
  const nd::GeneratedWorld world =
      nd::WorldGenerator(nd::WorldGenConfig{128, 0xC0FFEEull, 0u}).generate();
  const auto stop = std::chrono::steady_clock::now();
  const double elapsed_ms = std::chrono::duration<double, std::milli>(stop - start).count();

  REQUIRE(world.map.width == 128);
  REQUIRE(world.map.height == 128);
  REQUIRE(elapsed_ms < 200.0);
}

TEST_CASE("worldgen_global: layers, biomes, factions, rivers and sites are valid",
          "[worldgen_global]") {
  const nd::GeneratedWorld world =
      nd::WorldGenerator(nd::WorldGenConfig{256, 0xB10DEull, 0u}).generate();

  REQUIRE(world.map.width == 256);
  REQUIRE(world.map.height == 256);
  REQUIRE(world.map.cells.size() == 256u * 256u);
  REQUIRE(world.river_mask.size() == world.map.cells.size());

  for (const nd::WorldCell& cell : world.map.cells) {
    REQUIRE(cell.elevation_m <= nd::kMaxElevationM);
    REQUIRE(cell.moisture <= nd::kMaxMoisture);
    REQUIRE(cell.temperature_dk >= nd::kMinMapTemperatureDk);
    REQUIRE(cell.temperature_dk <= nd::kMaxMapTemperatureDk);
    REQUIRE(cell.biome < static_cast<std::uint8_t>(nd::Biome::Count));
    REQUIRE(nd::biome_name(cell.biome)[0] != '\0');
  }

  // 7 фракций-заглушек; суша принадлежит одной из них, море — никому.
  REQUIRE(world.factions.size() == nd::kFactionCount);
  for (std::size_t index = 0; index < world.factions.size(); ++index) {
    const nd::Faction& faction = world.factions[index];
    REQUIRE(static_cast<std::size_t>(faction.id) == index + 1u);
    REQUIRE(faction.seat_x >= 0);
    REQUIRE(faction.seat_y >= 0);
    REQUIRE(faction.seat_x < world.map.width);
    REQUIRE(faction.seat_y < world.map.height);
    REQUIRE(faction.archetype >= 1);
    REQUIRE(faction.archetype <= 20);
  }
  for (const nd::WorldCell& cell : world.map.cells) {
    if (nd::is_water(cell)) {
      REQUIRE(cell.faction == 0);
    } else {
      REQUIRE(cell.faction >= 1);
      REQUIRE(static_cast<std::uint32_t>(cell.faction) <= nd::kFactionCount);
    }
  }

  // Реки: непустые пути, 8-связные клетки, устье — море или кромка.
  REQUIRE_FALSE(world.rivers.empty());
  for (const nd::River& river : world.rivers) {
    REQUIRE_FALSE(river.cells.empty());
    REQUIRE(river.length == river.cells.size());
    REQUIRE(river.source_cell == river.cells.front());
    REQUIRE(river.mouth_cell == river.cells.back());
    REQUIRE((river.reaches_sea || river.reaches_edge));

    const std::int32_t mouth_x = cell_x(world, river.mouth_cell);
    const std::int32_t mouth_y = cell_y(world, river.mouth_cell);
    REQUIRE((world.map.cells[river.mouth_cell].elevation_m == 0 ||
             touches_edge(world, mouth_x, mouth_y)));

    for (std::size_t index = 0; index < river.cells.size(); ++index) {
      const std::uint32_t cell = river.cells[index];
      REQUIRE(cell < world.map.cells.size());
      REQUIRE(world.river_mask[cell] != 0);
      if (index > 0) {
        const std::int32_t previous_x = cell_x(world, river.cells[index - 1]);
        const std::int32_t previous_y = cell_y(world, river.cells[index - 1]);
        const std::int32_t dx = cell_x(world, cell) - previous_x;
        const std::int32_t dy = cell_y(world, cell) - previous_y;
        REQUIRE(dx >= -1);
        REQUIRE(dx <= 1);
        REQUIRE(dy >= -1);
        REQUIRE(dy <= 1);
        REQUIRE_FALSE((dx == 0 && dy == 0));
      }
    }
  }

  // Сайты не в воде и не на реке, помечены флагом поселения.
  REQUIRE_FALSE(world.sites.empty());
  for (const nd::Site& site : world.sites) {
    const nd::WorldCell* cell = world.cell(site.x, site.y);
    REQUIRE(cell != nullptr);
    REQUIRE(cell->elevation_m > 0);
    REQUIRE(cell->biome != static_cast<std::uint8_t>(nd::Biome::Ocean));
    REQUIRE_FALSE(world.is_river(site.x, site.y));
    REQUIRE((cell->site_flags & nd::kCellFlagSettlement) != 0);
    REQUIRE(site.faction >= 1);
    REQUIRE(static_cast<std::uint32_t>(site.faction) <= nd::kFactionCount);
  }
}

TEST_CASE("worldgen_global: roads connect every site with a Bresenham line",
          "[worldgen_global]") {
  const nd::GeneratedWorld world =
      nd::WorldGenerator(nd::WorldGenConfig{128, 0xA11CEull, 0u}).generate();

  REQUIRE(world.sites.size() > 1u);
  REQUIRE(world.roads.size() + 1 == world.sites.size());
  for (const nd::Road& road : world.roads) {
    REQUIRE(road.from_site < world.sites.size());
    REQUIRE(road.to_site < world.sites.size());
    REQUIRE(road.from_site != road.to_site);
    REQUIRE_FALSE(road.cells.empty());

    const nd::Site& from = world.sites[road.from_site];
    const nd::Site& to = world.sites[road.to_site];
    REQUIRE(road.cells.front() == cell_index(world, from.x, from.y));
    REQUIRE(road.cells.back() == cell_index(world, to.x, to.y));
  }
}

TEST_CASE("worldgen_global: default site count scales with area", "[worldgen_global]") {
  REQUIRE(nd::default_site_count(1024) == 800u);
  REQUIRE(nd::default_site_count(512) == 200u);
  REQUIRE(nd::default_site_count(256) == 50u);
  REQUIRE(nd::default_site_count(128) == 13u);
}

TEST_CASE("worldgen_global: 1024x1024 stays under 10 s and yields ~800 sites",
          "[worldgen_global][perf]") {
  const auto start = std::chrono::steady_clock::now();
  const nd::GeneratedWorld world =
      nd::WorldGenerator(nd::WorldGenConfig{1024, 0x1024A11CEull, 0u}).generate();
  const auto stop = std::chrono::steady_clock::now();
  const double elapsed_ms = std::chrono::duration<double, std::milli>(stop - start).count();

  REQUIRE(world.map.width == 1024);
  REQUIRE(world.map.height == 1024);
  REQUIRE(world.map.cells.size() == 1024u * 1024u);
  REQUIRE(elapsed_ms < 10000.0);

  REQUIRE(world.sites.size() >= 720u);
  REQUIRE(world.sites.size() <= 880u);
}
