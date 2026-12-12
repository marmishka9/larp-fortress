// tests/save/world/test_world_serializer.cpp — тесты задачи M3-SAVE-01.
//
// Зона: tests/save/world/** (AGENTS.md §2). Покрытие:
//   * 32^3 round-trip: тайлы (тип, temperature_dk, liquid/gas, material,
//     reserved), активные множества fluid/temp/gas, флаги и версия чанка;
//   * битый и усечённый payload отвергается без падения, target не портится;
//   * файловый API: атомарная запись, ошибки по значению на missing/truncated;
//   * 1M тайлов round-trip укладывается в 500 мс (грубый бюджет);
//   * повторные загрузки в тот же и в свежий World не текут (ASan-friendly).

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "contracts/world.hpp"
#include "world_serializer.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

int chunk_dim(int extent) {
  return (extent + nd::Chunk::SIZE - 1) / nd::Chunk::SIZE;
}

bool make_payload(nd::World& world, std::vector<std::byte>& out) {
  nd::Archive archive;
  archive.writing = true;
  if (!nd::WorldSerializer::serialize(archive, world)) {
    return false;
  }
  out = std::move(archive.storage);
  return true;
}

// Заполняет мир разнородными данными: границы, температура-сентинелы,
// жидкость/газ, материал, активные множества и флаги двух чанков.
void fill_sample_world(nd::World& world) {
  nd::Tile tile;
  tile.type = 7;
  tile.liquid = 2;
  tile.liquid_level = 5;
  tile.gas = 3;
  tile.gas_conc = 200;
  tile.light = 128;
  tile.flags = 0x00A5;
  tile.material = 42;
  tile.temperature_dk = 4500;
  tile.reserved = 0xDEADBEEFu;
  world.at({1, 2, 3}) = tile;

  world.at({0, 0, 0}).type = 1;
  world.at({31, 31, 31}).type = 2;
  world.at({16, 0, 0}).temperature_dk = nd::kInvalidTemperatureDk;
  world.at({0, 16, 0}).temperature_dk = nd::kMaxTemperatureDk;
  world.at({0, 0, 16}).liquid = 9;
  world.at({0, 0, 16}).gas = 4;

  nd::Chunk* first = world.chunk({0, 0, 0});
  first->flags = nd::kChunkFlagDirty | nd::kChunkFlagHasEntities;
  first->version = 5;
  first->fluid_active = {0, 17, 4095};
  first->temp_active = {1, 2};
  first->gas_active = {4095};

  nd::Chunk* last = world.chunk({1, 1, 1});
  last->flags = nd::kChunkFlagSleeping;
  last->version = 77;
  last->temp_active = {300};
}

// Полное сравнение двух миров: размер, каждый чанк (tiles, flags, version,
// три активных списка).
void expect_same_world(nd::World& a, nd::World& b) {
  REQUIRE(a.size.x == b.size.x);
  REQUIRE(a.size.y == b.size.y);
  REQUIRE(a.size.z == b.size.z);

  const int cx = chunk_dim(a.size.x);
  const int cy = chunk_dim(a.size.y);
  const int cz = chunk_dim(a.size.z);
  for (int z = 0; z < cz; ++z) {
    for (int y = 0; y < cy; ++y) {
      for (int x = 0; x < cx; ++x) {
        const nd::ChunkPos pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                               static_cast<std::int16_t>(z)};
        nd::Chunk* ca = a.chunk(pos);
        nd::Chunk* cb = b.chunk(pos);
        REQUIRE(ca != nullptr);
        REQUIRE(cb != nullptr);
        REQUIRE(ca->flags == cb->flags);
        REQUIRE(ca->version == cb->version);
        REQUIRE(std::memcmp(ca->tiles.data(), cb->tiles.data(),
                            sizeof(nd::Tile) * nd::Chunk::TILE_COUNT) == 0);
        REQUIRE(ca->fluid_active == cb->fluid_active);
        REQUIRE(ca->temp_active == cb->temp_active);
        REQUIRE(ca->gas_active == cb->gas_active);
      }
    }
  }
}

} // namespace

TEST_CASE("save_world: 32^3 round-trip preserves tiles, active sets and flags", "[save_world]") {
  nd::World original;
  original.size = {32, 32, 32};
  fill_sample_world(original);

  std::vector<std::byte> payload;
  REQUIRE(make_payload(original, payload));
  REQUIRE(payload.size() > sizeof(nd::Tile) * 32768); // header + 8 chunks of tiles

  nd::Archive reader;
  reader.writing = false;
  reader.storage = payload;
  reader.position = 0;

  nd::World restored;
  REQUIRE(nd::WorldSerializer::deserialize(reader, restored));
  REQUIRE(reader.ok());
  expect_same_world(original, restored);

  // Spot-check the fields that travel through the raw Tile block.
  REQUIRE(restored.at({1, 2, 3}).type == 7);
  REQUIRE(restored.at({1, 2, 3}).liquid == 2);
  REQUIRE(restored.at({1, 2, 3}).liquid_level == 5);
  REQUIRE(restored.at({1, 2, 3}).gas == 3);
  REQUIRE(restored.at({1, 2, 3}).gas_conc == 200);
  REQUIRE(restored.at({1, 2, 3}).light == 128);
  REQUIRE(restored.at({1, 2, 3}).flags == 0x00A5);
  REQUIRE(restored.at({1, 2, 3}).material == 42);
  REQUIRE(restored.at({1, 2, 3}).reserved == 0xDEADBEEFu);
  REQUIRE(restored.at({0, 0, 0}).type == 1);
  REQUIRE(restored.at({31, 31, 31}).type == 2);
  REQUIRE(restored.at({16, 0, 0}).temperature_dk == nd::kInvalidTemperatureDk);
  REQUIRE(restored.at({0, 16, 0}).temperature_dk == nd::kMaxTemperatureDk);
  REQUIRE(restored.at({0, 0, 16}).liquid == 9);
  REQUIRE(restored.at({0, 0, 16}).gas == 4);
}

TEST_CASE("save_world: truncated payloads are rejected and leave the target intact",
          "[save_world]") {
  nd::World original;
  original.size = {32, 32, 32};
  fill_sample_world(original);

  std::vector<std::byte> payload;
  REQUIRE(make_payload(original, payload));

  // Cut at header boundaries and inside the first chunk (tiles start at 32).
  const std::size_t cuts[] = {0,
                              1,
                              7,
                              8,
                              9,
                              11,
                              12,
                              15,
                              16,
                              21,
                              22,
                              25,
                              26,
                              32,
                              64,
                              payload.size() / 2,
                              payload.size() - 1};
  for (std::size_t cut : cuts) {
    nd::Archive reader;
    reader.writing = false;
    reader.storage.assign(payload.begin(), payload.begin() + static_cast<std::ptrdiff_t>(cut));
    reader.position = 0;

    // The target has a tile planted before the load; a failed load must not
    // replace or partially clear it.
    nd::World target;
    target.size = {32, 32, 32};
    target.at({1, 2, 3}).type = 99;
    REQUIRE_FALSE(nd::WorldSerializer::deserialize(reader, target));
    REQUIRE(target.at({1, 2, 3}).type == 99);
  }
}

TEST_CASE("save_world: corrupted magic, endian, version and lengths are rejected", "[save_world]") {
  nd::World original;
  original.size = {32, 32, 32};
  fill_sample_world(original);

  std::vector<std::byte> payload;
  REQUIRE(make_payload(original, payload));

  auto expect_corrupt_u32 = [&payload](std::size_t offset, std::uint32_t value) {
    std::vector<std::byte> bytes = payload;
    if (offset + sizeof(value) > bytes.size()) {
      return;
    }
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
    nd::Archive reader;
    reader.writing = false;
    reader.storage = std::move(bytes);
    reader.position = 0;
    nd::World target;
    REQUIRE_FALSE(nd::WorldSerializer::deserialize(reader, target));
  };

  // Bad magic: first byte is part of "NDWRLD01".
  {
    std::vector<std::byte> bytes = payload;
    bytes[0] = static_cast<std::byte>('X');
    nd::Archive reader;
    reader.writing = false;
    reader.storage = std::move(bytes);
    reader.position = 0;
    nd::World target;
    REQUIRE_FALSE(nd::WorldSerializer::deserialize(reader, target));
  }

  expect_corrupt_u32(8, 0x04030201u);  // byte-swapped endian tag
  expect_corrupt_u32(12, 2u);          // unknown payload version
  expect_corrupt_u32(22, 0xFFFFFFFFu); // impossible chunk count

  // First chunk's fluid_active count lives after pos + tiles + flags + version.
  expect_corrupt_u32(32 + sizeof(nd::Tile) * nd::Chunk::TILE_COUNT + 2 + 4, 0xFFFFFFFFu);
}

TEST_CASE("save_world: file API writes atomically and reports missing/truncated files",
          "[save_world]") {
  const std::filesystem::path dir = std::filesystem::temp_directory_path();
  std::error_code ignored;

  nd::World original;
  original.size = {32, 32, 32};
  fill_sample_world(original);

  const std::filesystem::path path = dir / "nd_save_world_roundtrip_9f3.bin";
  std::filesystem::remove(path, ignored);
  std::string error;
  REQUIRE(nd::save_world_file(path, original, &error));
  REQUIRE(error.empty());
  REQUIRE(std::filesystem::exists(path));

  std::filesystem::path temp = path;
  temp += ".tmp";
  REQUIRE_FALSE(std::filesystem::exists(temp));

  nd::World restored;
  error.clear();
  REQUIRE(nd::load_world_file(path, restored, &error));
  REQUIRE(error.empty());
  expect_same_world(original, restored);

  // Saving again over the same path replaces the file (atomic rename).
  original.at({1, 2, 3}).type = 55;
  REQUIRE(nd::save_world_file(path, original, &error));
  nd::World second;
  REQUIRE(nd::load_world_file(path, second, &error));
  REQUIRE(second.at({1, 2, 3}).type == 55);

  // Missing file: by-value error, no crash.
  const std::filesystem::path missing = dir / "nd_save_world_missing_9f3.bin";
  std::filesystem::remove(missing, ignored);
  error.clear();
  nd::World absent;
  REQUIRE_FALSE(nd::load_world_file(missing, absent, &error));
  REQUIRE_FALSE(error.empty());

  // Truncated file: by-value error, no crash.
  std::vector<std::byte> payload;
  REQUIRE(make_payload(original, payload));
  const std::filesystem::path truncated = dir / "nd_save_world_trunc_9f3.bin";
  {
    std::ofstream out(truncated, std::ios::binary | std::ios::trunc);
    REQUIRE(out.good());
    out.write(reinterpret_cast<const char*>(payload.data()),
              static_cast<std::streamsize>(payload.size() / 2));
    out.close();
    REQUIRE(out.good());
  }
  error.clear();
  nd::World damaged;
  REQUIRE_FALSE(nd::load_world_file(truncated, damaged, &error));
  REQUIRE_FALSE(error.empty());

  std::filesystem::remove(path, ignored);
  std::filesystem::remove(truncated, ignored);
}

TEST_CASE("save_world: 1M tile round-trip stays under 500 ms", "[save_world]") {
  nd::World world;
  world.size = {256, 256, 16}; // 16 * 16 * 1 chunks = 1,048,576 tiles
  world.at({0, 0, 0}).type = 1;
  world.at({255, 255, 15}).type = 2;
  world.at({128, 128, 8}).temperature_dk = 5123;

  const std::vector<std::uint16_t> expected_active = {0, 2048, 4095};
  nd::Chunk* chunk = world.chunk({7, 7, 0});
  REQUIRE(chunk != nullptr);
  chunk->fluid_active = expected_active;

  const auto start = std::chrono::steady_clock::now();

  nd::Archive writer;
  writer.writing = true;
  REQUIRE(nd::WorldSerializer::serialize(writer, world));
  REQUIRE(writer.storage.size() > static_cast<std::size_t>(sizeof(nd::Tile)) * 1'048'576);

  nd::Archive reader;
  reader.writing = false;
  reader.storage = std::move(writer.storage);
  reader.position = 0;
  nd::World restored;
  REQUIRE(nd::WorldSerializer::deserialize(reader, restored));

  const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::steady_clock::now() - start)
                              .count();

  REQUIRE(restored.at({0, 0, 0}).type == 1);
  REQUIRE(restored.at({255, 255, 15}).type == 2);
  REQUIRE(restored.at({128, 128, 8}).temperature_dk == 5123);
  REQUIRE(restored.chunk({7, 7, 0}) != nullptr);
  REQUIRE(restored.chunk({7, 7, 0})->fluid_active == expected_active);
  REQUIRE(elapsed_ms < 500);
}

TEST_CASE("save_world: repeated loads replace and free storage", "[save_world]") {
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "nd_save_world_repeat_9f3.bin";
  std::error_code ignored;
  std::filesystem::remove(path, ignored);

  nd::World source;
  source.size = {32, 32, 32};
  fill_sample_world(source);
  std::string error;
  REQUIRE(nd::save_world_file(path, source, &error));

  // Reuse one World: each load move-assigns a fresh grid over the old one.
  nd::World target;
  for (int i = 0; i < 8; ++i) {
    REQUIRE(nd::load_world_file(path, target, &error));
    REQUIRE(target.size.x == 32);
    REQUIRE(target.at({1, 2, 3}).type == 7);
    REQUIRE(target.at({1, 2, 3}).temperature_dk == 4500);
    target.at({0, 0, 0}).type = 99; // overwritten by the next load
    REQUIRE(target.at({0, 0, 0}).type == 99);
  }

  // Fresh World each time: allocation/teardown must not leak (ASan catches it).
  for (int i = 0; i < 8; ++i) {
    nd::World fresh;
    REQUIRE(nd::load_world_file(path, fresh, &error));
    REQUIRE(fresh.at({1, 2, 3}).type == 7);
    REQUIRE(fresh.chunk({0, 0, 0})->fluid_active.size() == 3);
  }

  std::filesystem::remove(path, ignored);
}
