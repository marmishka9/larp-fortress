// tests/spike/core/test_spike_core.cpp — unit-тесты SPK-CORE-01.
//
// Зона: tests/spike/core/** (AGENTS.md §2).
//
// Покрытие:
//   * копание твёрдого тайла пола, повторное копание и выход за границы;
//   * ASCII-кадр 32x32: размер, алфавит '#', '.', '@', изменение после копания;
//   * save/load round-trip: кадр, тик, seed, снимки сущностей, побайтовое
//     совпадение повторного save;
//   * 100 тиков детерминированы для одного seed и расходятся для другого;
//   * битый/отсутствующий файл сохранения не загружается.

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

#include "spike_core.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

namespace fs = std::filesystem;

bool same_needs(const nd::Needs& a, const nd::Needs& b) {
  return a.hunger == b.hunger && a.thirst == b.thirst && a.sleep == b.sleep &&
         a.comfort == b.comfort && a.hygiene == b.hygiene && a.social == b.social &&
         a.fun == b.fun && a.safety == b.safety;
}

bool same_snapshot(const nd::spike::EntitySnapshot& a, const nd::spike::EntitySnapshot& b) {
  return a.tile.x == b.tile.x && a.tile.y == b.tile.y && a.tile.z == b.tile.z &&
         same_needs(a.needs, b.needs) && a.mood.stress == b.mood.stress &&
         a.mood.mood == b.mood.mood;
}

bool same_snapshots(const std::array<nd::spike::EntitySnapshot, nd::spike::kEntityCount>& a,
                    const std::array<nd::spike::EntitySnapshot, nd::spike::kEntityCount>& b) {
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (!same_snapshot(a[i], b[i])) {
      return false;
    }
  }
  return true;
}

bool is_frame_glyph(char glyph) {
  return glyph == '#' || glyph == '.' || glyph == '@';
}

std::string read_file(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

bool write_file(const fs::path& path, std::string_view bytes) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) {
    return false;
  }
  out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  return static_cast<bool>(out);
}

fs::path temp_path(std::string_view name) {
  return fs::temp_directory_path() / std::string(name);
}

} // namespace

TEST_CASE("spike_core: dig empties a solid floor tile", "[spike_core]") {
  nd::spike::World world{1234};
  const nd::Vec3i target{10, 10, nd::spike::kFloorZ};

  REQUIRE(world.tile_at(target).type == nd::spike::TileType::Solid);
  REQUIRE(world.dig(target));
  REQUIRE(world.tile_at(target).type == nd::spike::TileType::Empty);
  REQUIRE(world.tile_at(target).material == 0);

  // Повторное копание уже пустого тайла ничего не меняет.
  REQUIRE_FALSE(world.dig(target));

  // Соседний тайл пола не тронут.
  const nd::Vec3i neighbour{0, 0, nd::spike::kFloorZ};
  REQUIRE(world.tile_at(neighbour).type == nd::spike::TileType::Solid);

  // Координаты вне сетки копать нельзя.
  REQUIRE_FALSE(world.dig(nd::Vec3i{-1, 0, 0}));
  REQUIRE_FALSE(world.dig(nd::Vec3i{0, -1, 0}));
  REQUIRE_FALSE(world.dig(nd::Vec3i{0, 0, -1}));
  REQUIRE_FALSE(world.dig(nd::Vec3i{nd::spike::kGridSize, 0, 0}));
  REQUIRE_FALSE(world.dig(nd::Vec3i{0, nd::spike::kGridSize, 0}));
  REQUIRE_FALSE(world.dig(nd::Vec3i{0, 0, nd::spike::kGridSize}));

  REQUIRE(nd::spike::World::in_bounds(target));
  REQUIRE_FALSE(nd::spike::World::in_bounds(nd::Vec3i{-1, 0, 0}));
}

TEST_CASE("spike_core: ASCII frame is 32x32 and shows the dug tile", "[spike_core]") {
  nd::spike::World world{7};
  const std::string before = world.frame();

  constexpr std::size_t kStride = static_cast<std::size_t>(nd::spike::kGridSize) + 1; // '\n'
  constexpr std::size_t kExpectedSize = kStride * static_cast<std::size_t>(nd::spike::kGridSize);

  REQUIRE(before.size() == kExpectedSize);

  std::size_t entity_count = 0;
  bool alphabet_ok = true;
  for (std::size_t i = 0; i < before.size(); ++i) {
    if (i % kStride == static_cast<std::size_t>(nd::spike::kGridSize)) {
      REQUIRE(before[i] == '\n');
      continue;
    }
    alphabet_ok = alphabet_ok && is_frame_glyph(before[i]);
    if (before[i] == '@') {
      ++entity_count;
    }
  }
  REQUIRE(alphabet_ok);
  REQUIRE(entity_count == static_cast<std::size_t>(nd::spike::kEntityCount));

  // До копания колонка (10, 10) — твёрдый пол.
  const std::size_t dug_cell = 10u * kStride + 10u;
  REQUIRE(before[dug_cell] == '#');

  REQUIRE(world.dig(nd::Vec3i{10, 10, nd::spike::kFloorZ}));
  const std::string after = world.frame();

  // После копания в этой колонке нет ни тайла, ни сущности — только '.'.
  REQUIRE(after[dug_cell] == '.');
  REQUIRE(after != before);
  REQUIRE(after.size() == kExpectedSize);
}

TEST_CASE("spike_core: save/load round-trip is identical", "[spike_core]") {
  const fs::path first_path = temp_path("spike_core_roundtrip_a.bin");
  const fs::path second_path = temp_path("spike_core_roundtrip_b.bin");
  fs::remove(first_path);
  fs::remove(second_path);

  nd::spike::World original{0xC0FFEEull};
  REQUIRE(original.dig(nd::Vec3i{10, 10, nd::spike::kFloorZ}));
  original.step(37);

  REQUIRE(original.save(first_path.string()));

  // Магия файла сохранения — первые 8 байт.
  const std::string raw = read_file(first_path);
  REQUIRE(raw.size() > nd::spike::kSaveMagic.size());
  REQUIRE(std::string_view(raw.data(), nd::spike::kSaveMagic.size()) ==
          std::string_view(nd::spike::kSaveMagic.data(), nd::spike::kSaveMagic.size()));

  nd::spike::World loaded{0};
  REQUIRE(loaded.load(first_path.string()));

  REQUIRE(loaded.tick() == original.tick());
  REQUIRE(loaded.tick() == 37);
  REQUIRE(loaded.seed() == original.seed());
  REQUIRE(loaded.frame() == original.frame());
  REQUIRE(same_snapshots(loaded.entity_snapshots(), original.entity_snapshots()));
  REQUIRE(loaded.tile_at(nd::Vec3i{10, 10, nd::spike::kFloorZ}).type == nd::spike::TileType::Empty);

  // Повторное сохранение загруженного мира даёт те же байты.
  REQUIRE(loaded.save(second_path.string()));
  REQUIRE(read_file(first_path) == read_file(second_path));

  fs::remove(first_path);
  fs::remove(second_path);
}

TEST_CASE("spike_core: 100 ticks are deterministic for one seed", "[spike_core]") {
  nd::spike::World first{1234};
  nd::spike::World second{1234};

  const auto initial = first.entity_snapshots();

  first.step(100);
  second.step(100);

  REQUIRE(first.tick() == 100);
  REQUIRE(second.tick() == 100);
  REQUIRE(first.frame() == second.frame());
  REQUIRE(same_snapshots(first.entity_snapshots(), second.entity_snapshots()));

  // Нужды убывают, а хотя бы один житель сдвинулся с места.
  const auto after = first.entity_snapshots();
  REQUIRE(after[0].needs.hunger < initial[0].needs.hunger);
  bool moved = false;
  for (std::size_t i = 0; i < after.size(); ++i) {
    moved = moved || after[i].tile.x != initial[i].tile.x || after[i].tile.y != initial[i].tile.y;
  }
  REQUIRE(moved);

  // Другой seed даёт другое состояние после тех же 100 тиков.
  nd::spike::World other{5678};
  other.step(100);
  REQUIRE_FALSE(same_snapshots(other.entity_snapshots(), first.entity_snapshots()));
}

TEST_CASE("spike_core: load rejects garbage and missing files", "[spike_core]") {
  const fs::path bad_path = temp_path("spike_core_bad.bin");
  REQUIRE(write_file(bad_path, "not a save file"));

  nd::spike::World world{1};
  REQUIRE_FALSE(world.load(bad_path.string()));
  fs::remove(bad_path);

  REQUIRE_FALSE(world.load(temp_path("spike_core_missing.bin").string()));
}
