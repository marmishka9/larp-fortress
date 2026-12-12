// tests/world/tile/test_tile_grid.cpp — тесты задачи M3-TILE-01.
//
// Зона: tests/world/tile/** (AGENTS.md §2). Покрытие:
//   * 32^3: in_bounds на границах и за ними, at/chunk на кромках чанков;
//   * швы чанков по x/y/z: соседние кромки живут в разных Chunk и не
//     перекрывают друг друга;
//   * mark_dirty выставляет kChunkFlagDirty только у чанка-владельца;
//   * активные множества fluid/temp/gas добавляются без дублей и очищаются;
//   * температурная инициализация всех свежих тайлов = kRoomTemperatureDk;
//   * создание/освобождение ~1M тайлов (ASan-friendly: вся память за RAII).

#include <cstddef>
#include <cstdint>

#include "contracts/world.hpp"
#include "tile_grid.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

// Локальный индекс тайла в чанке: x — самый быстрый, затем y, затем z.
std::uint16_t expected_local(int x, int y, int z) {
  return static_cast<std::uint16_t>((z * nd::Chunk::SIZE + y) * nd::Chunk::SIZE + x);
}

} // namespace

TEST_CASE("world_tile: 32^3 in_bounds covers edges and rejects outside", "[world_tile]") {
  nd::World world;
  world.size = {32, 32, 32};

  REQUIRE(world.in_bounds({0, 0, 0}));
  REQUIRE(world.in_bounds({31, 31, 31}));
  REQUIRE(world.in_bounds({31, 0, 0}));
  REQUIRE(world.in_bounds({0, 31, 0}));
  REQUIRE(world.in_bounds({0, 0, 31}));

  REQUIRE_FALSE(world.in_bounds({-1, 0, 0}));
  REQUIRE_FALSE(world.in_bounds({0, -1, 0}));
  REQUIRE_FALSE(world.in_bounds({0, 0, -1}));
  REQUIRE_FALSE(world.in_bounds({32, 0, 0}));
  REQUIRE_FALSE(world.in_bounds({0, 32, 0}));
  REQUIRE_FALSE(world.in_bounds({0, 0, 32}));
  REQUIRE_FALSE(world.in_bounds({32, 32, 32}));
}

TEST_CASE("world_tile: chunk seams along x, y and z do not alias", "[world_tile]") {
  nd::World world;
  world.size = {32, 32, 32};

  // --- x seam: (15,0,0) in chunk 0, (16,0,0) in chunk 1.
  world.at({15, 0, 0}).type = 7;
  world.at({16, 0, 0}).type = 8;
  REQUIRE(world.at({15, 0, 0}).type == 7);
  REQUIRE(world.at({16, 0, 0}).type == 8);

  nd::Chunk* chunk_x0 = world.chunk({0, 0, 0});
  nd::Chunk* chunk_x1 = world.chunk({1, 0, 0});
  REQUIRE(chunk_x0 != nullptr);
  REQUIRE(chunk_x1 != nullptr);
  REQUIRE(chunk_x0 != chunk_x1);
  REQUIRE(chunk_x0->tiles[expected_local(15, 0, 0)].type == 7);
  REQUIRE(chunk_x1->tiles[expected_local(0, 0, 0)].type == 8);

  // --- y seam: (0,15,0) in chunk y=0, (0,16,0) in chunk y=1.
  world.at({0, 15, 0}).type = 9;
  world.at({0, 16, 0}).type = 10;
  REQUIRE(world.at({0, 15, 0}).type == 9);
  REQUIRE(world.at({0, 16, 0}).type == 10);

  nd::Chunk* chunk_y0 = world.chunk({0, 0, 0});
  nd::Chunk* chunk_y1 = world.chunk({0, 1, 0});
  REQUIRE(chunk_y0 != nullptr);
  REQUIRE(chunk_y1 != nullptr);
  REQUIRE(chunk_y0 != chunk_y1);
  REQUIRE(chunk_y0->tiles[expected_local(0, 15, 0)].type == 9);
  REQUIRE(chunk_y1->tiles[expected_local(0, 0, 0)].type == 10);

  // --- z seam: (0,0,15) in chunk z=0, (0,0,16) in chunk z=1.
  world.at({0, 0, 15}).type = 11;
  world.at({0, 0, 16}).type = 12;
  REQUIRE(world.at({0, 0, 15}).type == 11);
  REQUIRE(world.at({0, 0, 16}).type == 12);

  nd::Chunk* chunk_z0 = world.chunk({0, 0, 0});
  nd::Chunk* chunk_z1 = world.chunk({0, 0, 1});
  REQUIRE(chunk_z0 != nullptr);
  REQUIRE(chunk_z1 != nullptr);
  REQUIRE(chunk_z0 != chunk_z1);
  REQUIRE(chunk_z0->tiles[expected_local(0, 0, 15)].type == 11);
  REQUIRE(chunk_z1->tiles[expected_local(0, 0, 0)].type == 12);
}

TEST_CASE("world_tile: chunk lookup matches the 32^3 grid extent", "[world_tile]") {
  nd::World world;
  world.size = {32, 32, 32};

  // 32 / 16 = 2 chunks per axis, valid chunk coords are 0 and 1.
  REQUIRE(world.chunk({0, 0, 0}) != nullptr);
  REQUIRE(world.chunk({1, 1, 1}) != nullptr);

  REQUIRE(world.chunk({-1, 0, 0}) == nullptr);
  REQUIRE(world.chunk({0, -1, 0}) == nullptr);
  REQUIRE(world.chunk({0, 0, -1}) == nullptr);
  REQUIRE(world.chunk({2, 0, 0}) == nullptr);
  REQUIRE(world.chunk({0, 2, 0}) == nullptr);
  REQUIRE(world.chunk({0, 0, 2}) == nullptr);

  // at() outside the grid yields a valid fallback and does not crash.
  REQUIRE(world.at({32, 0, 0}).temperature_dk == nd::kRoomTemperatureDk);
  REQUIRE(world.at({-1, 0, 0}).temperature_dk == nd::kRoomTemperatureDk);
}

TEST_CASE("world_tile: mark_dirty flags only the owning chunk", "[world_tile]") {
  nd::World world;
  world.size = {32, 32, 32};

  nd::Chunk* first = world.chunk({0, 0, 0});
  nd::Chunk* last = world.chunk({1, 1, 1});
  REQUIRE(first != nullptr);
  REQUIRE(last != nullptr);
  REQUIRE((first->flags & nd::kChunkFlagDirty) == 0);
  REQUIRE((last->flags & nd::kChunkFlagDirty) == 0);

  world.mark_dirty({5, 6, 7}); // chunk (0,0,0)
  REQUIRE((first->flags & nd::kChunkFlagDirty) != 0);
  REQUIRE((last->flags & nd::kChunkFlagDirty) == 0);

  world.mark_dirty({31, 31, 31}); // chunk (1,1,1)
  REQUIRE((last->flags & nd::kChunkFlagDirty) != 0);

  // Out-of-bounds coordinates are a no-op, not a crash.
  world.mark_dirty({-1, 0, 0});
  world.mark_dirty({32, 0, 0});
  world.mark_dirty({0, 0, -5});
}

TEST_CASE("world_tile: active sets add without duplicates and clear", "[world_tile]") {
  nd::World world;
  world.size = {16, 16, 16}; // exactly one chunk

  nd::Chunk* chunk = world.chunk({0, 0, 0});
  REQUIRE(chunk != nullptr);
  REQUIRE(chunk->fluid_active.empty());
  REQUIRE(chunk->temp_active.empty());
  REQUIRE(chunk->gas_active.empty());

  // Each ActiveSet maps to its own list, never to a shared one.
  REQUIRE(&nd::active_list(*chunk, nd::ActiveSet::Fluid) == &chunk->fluid_active);
  REQUIRE(&nd::active_list(*chunk, nd::ActiveSet::Temperature) == &chunk->temp_active);
  REQUIRE(&nd::active_list(*chunk, nd::ActiveSet::Gas) == &chunk->gas_active);

  REQUIRE(nd::activate(*chunk, nd::ActiveSet::Fluid, 10));
  REQUIRE(nd::activate(*chunk, nd::ActiveSet::Fluid, 11));
  REQUIRE_FALSE(nd::activate(*chunk, nd::ActiveSet::Fluid, 10)); // no duplicate
  REQUIRE(chunk->fluid_active.size() == 2);
  REQUIRE(nd::is_active(*chunk, nd::ActiveSet::Fluid, 11));
  REQUIRE_FALSE(nd::is_active(*chunk, nd::ActiveSet::Fluid, 12));

  REQUIRE(nd::activate(*chunk, nd::ActiveSet::Temperature, 4095));
  REQUIRE(chunk->temp_active.size() == 1);
  REQUIRE(nd::activate(*chunk, nd::ActiveSet::Gas, 7));
  REQUIRE(chunk->gas_active.size() == 1);

  // Out-of-range local indices are rejected, not stored.
  REQUIRE_FALSE(nd::activate(*chunk, nd::ActiveSet::Fluid, 4096));

  nd::clear_active(*chunk, nd::ActiveSet::Fluid);
  REQUIRE(chunk->fluid_active.empty());
  REQUIRE(nd::is_active(*chunk, nd::ActiveSet::Temperature, 4095));

  nd::clear_active(*chunk, nd::ActiveSet::Temperature);
  nd::clear_active(*chunk, nd::ActiveSet::Gas);
  REQUIRE(chunk->temp_active.empty());
  REQUIRE(chunk->gas_active.empty());
}

TEST_CASE("world_tile: fresh tiles start at room temperature", "[world_tile]") {
  nd::World world;
  world.size = {32, 32, 32};

  const nd::Vec3i probes[] = {{0, 0, 0},  {15, 15, 15}, {16, 16, 16}, {31, 31, 31}, {31, 0, 0},
                              {0, 31, 0}, {0, 0, 31},   {16, 0, 0},   {0, 16, 0},   {0, 0, 16}};
  for (const nd::Vec3i& p : probes) {
    REQUIRE(world.at(p).temperature_dk == nd::kRoomTemperatureDk);
    REQUIRE(world.at(p).liquid == 0);
    REQUIRE(world.at(p).gas == 0);
    REQUIRE(world.at(p).liquid_level == 0);
    REQUIRE(world.at(p).gas_conc == 0);
  }

  // A const view of an initialised world sees the same room-temperature cells.
  const nd::World& view = world;
  REQUIRE(view.at({31, 31, 31}).temperature_dk == nd::kRoomTemperatureDk);

  // The contract default is room temperature as well.
  const nd::Tile default_tile{};
  REQUIRE(default_tile.temperature_dk == nd::kRoomTemperatureDk);
  REQUIRE(sizeof(nd::Tile) == 16);
}

TEST_CASE("world_tile: 32^3 and 1M tiles allocate and free cleanly", "[world_tile]") {
  // Chunk dims for 32^3: 2 * 2 * 2 = 8 chunks, 8 * 4096 = 32768 tiles.
  {
    nd::TileGrid grid;
    grid.reset({32, 32, 32});
    REQUIRE(grid.chunk_count() == 8);
    REQUIRE(grid.tile_count() == 32768);
    REQUIRE(grid.in_bounds({31, 31, 31}));
    REQUIRE_FALSE(grid.in_bounds({32, 0, 0}));
  }

  // 256 * 256 * 16 = 1,048,576 tiles (16 * 16 * 1 = 256 chunks, ~16 MiB).
  {
    nd::TileGrid grid;
    grid.reset({256, 256, 16});
    REQUIRE(grid.chunk_count() == 256);
    REQUIRE(grid.tile_count() == 1'048'576);
    grid.at({0, 0, 0}).type = 1;
    grid.at({255, 255, 15}).type = 2;
    REQUIRE(grid.at({0, 0, 0}).type == 1);
    REQUIRE(grid.at({255, 255, 15}).type == 2);
    REQUIRE(grid.chunk({15, 15, 0}) != nullptr);
    REQUIRE(grid.chunk({16, 0, 0}) == nullptr); // only 16 chunks along x
  }

  // World is RAII: repeated create/destroy must not leak (ASan catches it).
  for (int iteration = 0; iteration < 8; ++iteration) {
    nd::World world;
    world.size = {64, 64, 64}; // 4^3 = 64 chunks, 262144 tiles
    world.at({0, 0, 0}).type = 3;
    world.at({63, 63, 63}).temperature_dk = nd::kMaxTemperatureDk;
    REQUIRE(world.at({63, 63, 63}).temperature_dk == nd::kMaxTemperatureDk);
    REQUIRE(world.chunk({3, 3, 3}) != nullptr);
  }
}
