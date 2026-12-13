// tests/world/tile/test_chunk_residency.cpp — тесты задачи M3-CHUNK-02.
//
// Зона: tests/world/tile/** (AGENTS.md §2). Покрытие LRU-residency и
// стриминга чанков без изменения World API:
//   * LRU выгружает самый давний чанк, повторный доступ восстанавливает;
//   * dirty-состояние (флаги, version, активные множества, тайлы) не теряется
//     при выгрузке и перезагрузке;
//   * чистый чанк после выгрузки перезагружается как дефолтный (комната);
//   * лимит памяти ограничивает резидентный набор на 256^3, не теряя
//     логический размер мира;
//   * дефолтный лимит 0 (unlimited) сохраняет стабильные указатели;
//   * 10k обращений к резидентному набору укладываются в 5 мс Debug.

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "contracts/world.hpp"
#include "tile_grid.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::Vec3i v(int x, int y, int z) {
  return nd::Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                   static_cast<std::int16_t>(z)};
}

nd::ChunkPos cp(int x, int y, int z) {
  return nd::ChunkPos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                      static_cast<std::int16_t>(z)};
}

} // namespace

TEST_CASE("world_tile: LRU evicts the least recent chunk and reload restores", "[world_tile]") {
  nd::TileGrid grid;
  grid.reset({64, 16, 16}); // 4 x 1 x 1 = 4 chunks
  REQUIRE(grid.chunk_count() == 4);

  grid.set_resident_limit(2);
  REQUIRE(grid.resident_limit() == 2);

  const nd::ChunkPos a = cp(0, 0, 0);
  const nd::ChunkPos b = cp(1, 0, 0);
  const nd::ChunkPos c = cp(2, 0, 0);

  REQUIRE(grid.chunk(a) != nullptr);
  REQUIRE(grid.chunk(b) != nullptr);
  REQUIRE(grid.resident_count() == 2);

  // Refresh `a`, so `b` becomes the least recently used chunk.
  REQUIRE(grid.chunk(a) != nullptr);
  REQUIRE(grid.chunk(c) != nullptr); // forces an eviction

  REQUIRE(grid.resident_count() == 2);
  REQUIRE(grid.is_resident(a));
  REQUIRE_FALSE(grid.is_resident(b));
  REQUIRE(grid.is_resident(c));
  REQUIRE(grid.chunk_evictions() == 1);

  // Re-accessing the evicted chunk loads it again (streaming), re-evicting `b`.
  REQUIRE(grid.chunk(b) != nullptr);
  REQUIRE(grid.is_resident(b));
  REQUIRE(grid.chunk_loads() == 4); // a, b, c and the reload of b
}

TEST_CASE("world_tile: dirty tile state survives eviction and reload", "[world_tile]") {
  nd::TileGrid grid;
  grid.reset({64, 16, 16});
  grid.set_resident_limit(2);

  const nd::ChunkPos a = cp(0, 0, 0);
  const nd::ChunkPos b = cp(1, 0, 0);
  const nd::ChunkPos c = cp(2, 0, 0);

  // Write into chunk `a` and mark it dirty: tile data + temperature + flags.
  grid.at(v(0, 0, 0)).type = 42;
  grid.at(v(0, 0, 0)).temperature_dk = nd::kMaxTemperatureDk;
  grid.at(v(5, 6, 7)).type = 99;
  grid.mark_dirty(v(0, 0, 0));
  grid.mark_dirty(v(5, 6, 7)); // same chunk

  nd::Chunk* chunk_a = grid.chunk(a);
  REQUIRE(chunk_a != nullptr);
  chunk_a->version = 7;
  REQUIRE(nd::activate(*chunk_a, nd::ActiveSet::Fluid, 5));
  REQUIRE(nd::activate(*chunk_a, nd::ActiveSet::Temperature, 4095));

  // Fill the resident set, then evict `a` by loading `b` and `c`.
  REQUIRE(grid.chunk(b) != nullptr); // resident: a, b (a is LRU tail)
  REQUIRE(grid.chunk(c) != nullptr); // evicts a, spills the dirty payload
  REQUIRE_FALSE(grid.is_resident(a));

  // Reload: every dirty bit, the version and the active sets must come back.
  const nd::Tile& t0 = grid.at(v(0, 0, 0));
  REQUIRE(t0.type == 42);
  REQUIRE(t0.temperature_dk == nd::kMaxTemperatureDk);
  REQUIRE(grid.at(v(5, 6, 7)).type == 99);

  const nd::Chunk* reloaded = grid.chunk(a);
  REQUIRE(reloaded != nullptr);
  REQUIRE((reloaded->flags & nd::kChunkFlagDirty) != 0);
  REQUIRE(reloaded->version == 7);
  REQUIRE(nd::is_active(*reloaded, nd::ActiveSet::Fluid, 5));
  REQUIRE(nd::is_active(*reloaded, nd::ActiveSet::Temperature, 4095));
}

TEST_CASE("world_tile: a clean evicted chunk reloads as the default chunk", "[world_tile]") {
  nd::TileGrid grid;
  grid.reset({64, 16, 16});
  grid.set_resident_limit(1);

  const nd::ChunkPos a = cp(0, 0, 0);
  const nd::ChunkPos b = cp(1, 0, 0);

  REQUIRE(grid.chunk(a) != nullptr); // clean, default chunk
  REQUIRE(grid.chunk(b) != nullptr); // evicts `a`
  REQUIRE_FALSE(grid.is_resident(a));

  const nd::Chunk* reloaded = grid.chunk(a);
  REQUIRE(reloaded != nullptr);
  REQUIRE(reloaded->flags == 0);
  REQUIRE(reloaded->version == 0);
  REQUIRE(reloaded->tiles[0].temperature_dk == nd::kRoomTemperatureDk);
  REQUIRE(reloaded->fluid_active.empty());
  REQUIRE(reloaded->temp_active.empty());
  REQUIRE(reloaded->gas_active.empty());
  REQUIRE(grid.resident_count() == 1);
}

TEST_CASE("world_tile: unlimited residency keeps every touched chunk hot", "[world_tile]") {
  nd::TileGrid grid;
  grid.reset({64, 64, 64}); // 4^3 = 64 chunks
  REQUIRE(grid.resident_limit() == 0);

  nd::Chunk* first = grid.chunk(cp(0, 0, 0));
  REQUIRE(first != nullptr);

  for (int z = 0; z < 4; ++z) {
    for (int y = 0; y < 4; ++y) {
      for (int x = 0; x < 4; ++x) {
        REQUIRE(grid.chunk(cp(x, y, z)) != nullptr);
      }
    }
  }

  REQUIRE(grid.resident_count() == 64);
  REQUIRE(grid.chunk_evictions() == 0);
  // Without a limit pointers stay stable — the path tile view relies on it.
  REQUIRE(grid.chunk(cp(0, 0, 0)) == first);
}

TEST_CASE("world_tile: 256^3 stays under the memory limit", "[world_tile]") {
  nd::TileGrid grid;
  grid.reset({256, 256, 256});
  REQUIRE(grid.chunk_count() == 4096);
  REQUIRE(grid.tile_count() == 4096ull * static_cast<std::size_t>(nd::Chunk::TILE_COUNT));

  grid.set_resident_limit(64);

  std::size_t visited = 0;
  for (int z = 0; z < 16; ++z) {
    for (int y = 0; y < 16; ++y) {
      for (int x = 0; x < 16; ++x) {
        REQUIRE(grid.chunk(cp(x, y, z)) != nullptr);
        ++visited;
      }
    }
  }
  REQUIRE(visited == 4096);

  // The resident working set never exceeds the limit; clean evictions are
  // dropped, so the payload memory is bounded by the limit, not the world size.
  REQUIRE(grid.resident_count() == 64);
  REQUIRE(grid.resident_bytes() <= 64 * nd::TileGrid::kResidentChunkBytes);
  REQUIRE(grid.chunk_loads() == 4096);
  REQUIRE(grid.chunk_evictions() == 4096 - 64);

  // The most recently touched chunk is still hot; the first one was evicted.
  REQUIRE(grid.is_resident(cp(15, 15, 15)));
  REQUIRE_FALSE(grid.is_resident(cp(0, 0, 0)));

  // A dropped chunk still reloads on demand.
  REQUIRE(grid.chunk(cp(0, 0, 0)) != nullptr);
  REQUIRE(grid.is_resident(cp(0, 0, 0)));
  REQUIRE(grid.chunk_count() == 4096); // logical extent is unchanged
}

TEST_CASE("world_tile: memory budget maps bytes to a resident chunk limit", "[world_tile]") {
  nd::TileGrid grid;
  grid.reset({64, 64, 64});

  grid.set_memory_budget(8 * nd::TileGrid::kResidentChunkBytes);
  REQUIRE(grid.resident_limit() == 8);

  grid.set_memory_budget(1); // a non-zero budget keeps at least one chunk
  REQUIRE(grid.resident_limit() == 1);

  grid.set_memory_budget(0); // 0 = unlimited
  REQUIRE(grid.resident_limit() == 0);
}

TEST_CASE("world_tile: shrinking the limit evicts down immediately", "[world_tile]") {
  nd::TileGrid grid;
  grid.reset({64, 64, 64}); // 64 chunks, unlimited by default

  const std::size_t before = grid.resident_count();
  REQUIRE(before == 0);

  for (int z = 0; z < 4; ++z) {
    for (int y = 0; y < 4; ++y) {
      for (int x = 0; x < 4; ++x) {
        REQUIRE(grid.chunk(cp(x, y, z)) != nullptr);
      }
    }
  }
  REQUIRE(grid.resident_count() == 64);

  grid.set_resident_limit(8);
  REQUIRE(grid.resident_count() == 8);
  REQUIRE(grid.chunk_evictions() == 64 - 8);
}

TEST_CASE("world_tile: 10k residency hits fit the Debug budget", "[world_tile][perf]") {
  nd::TileGrid grid;
  grid.reset({256, 256, 256});
  grid.set_resident_limit(64);

  // A 64-chunk working set that exactly fills the limit, so the measured
  // accesses are LRU hits (the streaming load path is exercised elsewhere).
  std::array<nd::ChunkPos, 64> working{};
  for (int i = 0; i < 64; ++i) {
    working[static_cast<std::size_t>(i)] = cp(i % 4, (i / 4) % 4, i / 16);
  }
  for (const nd::ChunkPos& pos : working) {
    REQUIRE(grid.chunk(pos) != nullptr);
  }
  REQUIRE(grid.resident_count() == 64);

  std::uint32_t checksum = 0;
  const auto start = std::chrono::steady_clock::now();
  for (int i = 0; i < 10000; ++i) {
    nd::Chunk* chunk = grid.chunk(working[static_cast<std::size_t>(i % 64)]);
    checksum += chunk->tiles[static_cast<std::size_t>(i & 0xFF)].type;
  }
  const auto end = std::chrono::steady_clock::now();
  const double milliseconds = std::chrono::duration<double, std::milli>(end - start).count();

  std::printf("world_tile residency: 10000 hits in %.3f ms (Debug), checksum=%u\n", milliseconds,
              checksum);
  REQUIRE(grid.chunk_evictions() == 0); // pure hit path, no reloads
  REQUIRE(milliseconds < 5.0);
}
