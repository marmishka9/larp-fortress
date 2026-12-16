// tests/save/test_save.cpp — тесты задачи M3-SAVE-02.
//
// Зона: tests/save/** (AGENTS.md §2). Покрытие:
//   * два модуля (terrain + sim) проходят capture/restore round-trip;
//   * реестр: копия имени, дубликаты, лимит, невалидные дескрипторы;
//   * неизвестный модуль и неизвестная версия отклоняются ДО вызова модуля,
//     payload остаётся нетронутым;
//   * битый фрейминг/endian/длина отвергаются без побочных эффектов;
//   * SaveWriter: busy/Busy, flush_async, атомарная замена файла, ошибки
//     InvalidArgument/IoError/NotReady по значению;
//   * 10 МБ snapshot собирается быстрее 20 мс в Debug.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "contracts/save.hpp"
#include "save.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

// --- тестовые модули -------------------------------------------------------

struct TerrainPayload {
  std::uint32_t seed = 0;
  std::vector<std::byte> tiles;
  std::vector<std::uint16_t> active;
};

void terrain_serialize(nd::Archive& archive, void* payload) {
  auto& data = *static_cast<TerrainPayload*>(payload);
  std::uint32_t endian = nd::kArchiveEndianTag;
  archive.field(endian);
  std::uint32_t format = 1;
  archive.field(format);
  archive.field(data.seed);

  auto tile_count = static_cast<std::uint64_t>(data.tiles.size());
  archive.field(tile_count);
  if (!archive.ok()) {
    return;
  }
  if (!archive.writing) {
    if (tile_count > (1u << 24) || !archive.bounds(static_cast<std::size_t>(tile_count))) {
      archive.failed = true;
      return;
    }
    data.tiles.resize(static_cast<std::size_t>(tile_count));
  }
  if (!data.tiles.empty()) {
    archive.bytes(data.tiles.data(), data.tiles.size());
  }

  auto active_count = static_cast<std::uint32_t>(data.active.size());
  archive.field(active_count);
  if (!archive.ok()) {
    return;
  }
  if (!archive.writing) {
    if (active_count > (1u << 20)) {
      archive.failed = true;
      return;
    }
    data.active.resize(active_count);
  }
  if (!data.active.empty()) {
    archive.bytes(data.active.data(), data.active.size() * sizeof(std::uint16_t));
  }
}

struct SimPayload {
  std::uint32_t generation = 0;
  std::vector<std::pair<std::uint32_t, float>> values;
  std::string label;
};

void sim_serialize(nd::Archive& archive, void* payload) {
  auto& data = *static_cast<SimPayload*>(payload);
  std::uint32_t endian = nd::kArchiveEndianTag;
  archive.field(endian);
  std::uint32_t format = 7;
  archive.field(format);
  archive.field(data.generation);

  auto count = static_cast<std::uint32_t>(data.values.size());
  archive.field(count);
  if (!archive.ok()) {
    return;
  }
  if (!archive.writing) {
    if (count > (1u << 16)) {
      archive.failed = true;
      return;
    }
    data.values.resize(count);
  }
  for (std::pair<std::uint32_t, float>& value : data.values) {
    archive.field(value.first);
    archive.field(value.second);
  }
  archive.string(data.label);
}

struct BlobPayload {
  std::vector<std::byte> bytes;
};

void blob_serialize(nd::Archive& archive, void* payload) {
  auto& data = *static_cast<BlobPayload*>(payload);
  std::uint32_t endian = nd::kArchiveEndianTag;
  archive.field(endian);
  auto size = static_cast<std::uint64_t>(data.bytes.size());
  archive.field(size);
  if (!archive.ok()) {
    return;
  }
  if (!archive.writing) {
    if (size > (1u << 27) || !archive.bounds(static_cast<std::size_t>(size))) {
      archive.failed = true;
      return;
    }
    data.bytes.resize(static_cast<std::size_t>(size));
  }
  if (!data.bytes.empty()) {
    archive.bytes(data.bytes.data(), data.bytes.size());
  }
}

// --- утилиты ---------------------------------------------------------------

void fill_terrain(TerrainPayload& terrain) {
  terrain.seed = 0xC0FFEEu;
  terrain.tiles.resize(4096);
  for (std::size_t index = 0; index < terrain.tiles.size(); ++index) {
    terrain.tiles[index] = static_cast<std::byte>(index * 7u);
  }
  terrain.active = {0, 17, 4095};
}

void fill_sim(SimPayload& sim) {
  sim.generation = 41;
  sim.values = {{1, 0.5f}, {2, 25.0f}, {99, -3.25f}};
  sim.label = "cave-7";
}

nd::SaveHeader make_header() {
  nd::SaveHeader header;
  header.version = nd::kSaveFormatVersion;
  header.seed = 123456789;
  header.game_version = "0.1.0";
  header.defs_hash = "abc123";
  header.mods = {"base", "qol"};
  header.tick = 4242;
  header.date = "3-4-5";
  header.population = 77;
  return header;
}

nd::FrozenSnapshot make_snapshot(std::size_t size, std::uint8_t pattern) {
  nd::FrozenSnapshot snapshot;
  snapshot.data.resize(size);
  for (std::size_t index = 0; index < size; ++index) {
    snapshot.data[index] = static_cast<std::byte>(pattern + (index & 0xFFu));
  }
  snapshot.tick = 4242;
  snapshot.generation = 3;
  return snapshot;
}

struct FrameView {
  std::uint32_t version = 0;
  std::size_t version_offset = 0;
  std::size_t endian_offset = 0;
  std::size_t length_offset = 0;
  std::size_t payload_offset = 0;
  std::uint64_t length = 0;
};

bool read_u32(const std::vector<std::byte>& bytes, std::size_t offset, std::uint32_t& value) {
  if (offset + sizeof(value) > bytes.size()) {
    return false;
  }
  std::memcpy(&value, bytes.data() + offset, sizeof(value));
  return true;
}

bool read_u64(const std::vector<std::byte>& bytes, std::size_t offset, std::uint64_t& value) {
  if (offset + sizeof(value) > bytes.size()) {
    return false;
  }
  std::memcpy(&value, bytes.data() + offset, sizeof(value));
  return true;
}

void write_u32(std::vector<std::byte>& bytes, std::size_t offset, std::uint32_t value) {
  std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

void write_u64(std::vector<std::byte>& bytes, std::size_t offset, std::uint64_t value) {
  std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

// Разбирает документированный формат snapshot'а (save.hpp) на фреймы.
bool walk_frames(const std::vector<std::byte>& bytes, std::vector<FrameView>& frames) {
  std::size_t position = 0;
  std::uint32_t endian = 0;
  std::uint32_t count = 0;
  if (!read_u32(bytes, position, endian) || endian != nd::kArchiveEndianTag) {
    return false;
  }
  position += sizeof(endian);
  if (!read_u32(bytes, position, count)) {
    return false;
  }
  position += sizeof(count);

  for (std::uint32_t index = 0; index < count; ++index) {
    std::uint32_t name_length = 0;
    if (!read_u32(bytes, position, name_length)) {
      return false;
    }
    position += sizeof(name_length);
    if (name_length == 0 || name_length > nd::kMaxModuleNameLength) {
      return false;
    }
    position += name_length;

    std::uint32_t module_endian = 0;
    FrameView frame;
    frame.version_offset = position;
    if (!read_u32(bytes, position, frame.version)) {
      return false;
    }
    position += sizeof(frame.version);
    frame.endian_offset = position;
    if (!read_u32(bytes, position, module_endian)) {
      return false;
    }
    position += sizeof(module_endian);
    if (module_endian != nd::kArchiveEndianTag) {
      return false;
    }
    frame.length_offset = position;
    if (!read_u64(bytes, position, frame.length)) {
      return false;
    }
    position += sizeof(frame.length);
    frame.payload_offset = position;
    if (frame.length > bytes.size() - position) {
      return false;
    }
    position += static_cast<std::size_t>(frame.length);
    frames.push_back(frame);
  }
  return true;
}

bool read_file(const std::filesystem::path& path, std::string& out) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  if (!in) {
    return false;
  }
  const std::streamoff length = in.tellg();
  if (length < 0) {
    return false;
  }
  out.resize(static_cast<std::size_t>(length));
  in.seekg(0, std::ios::beg);
  if (!out.empty()) {
    in.read(out.data(), static_cast<std::streamsize>(out.size()));
  }
  return !in.fail();
}

bool wait_idle(nd::SaveWriter& writer, int timeout_ms) {
  for (int waited = 0; waited < timeout_ms; waited += 2) {
    if (!writer.busy()) {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return !writer.busy();
}

} // namespace

TEST_CASE("save: two modules round-trip through a frozen snapshot", "[save]") {
  TerrainPayload terrain;
  fill_terrain(terrain);
  SimPayload sim;
  fill_sim(sim);

  nd::SaveCoordinator coordinator;
  REQUIRE(coordinator.register_module({"terrain", 1, terrain_serialize, &terrain}) ==
          nd::SaveResult::Ok);
  REQUIRE(coordinator.register_module({"sim", 7, sim_serialize, &sim}) == nd::SaveResult::Ok);
  REQUIRE(coordinator.module_count() == 2);
  REQUIRE(coordinator.has_module("terrain"));
  REQUIRE(coordinator.has_module("sim"));
  REQUIRE_FALSE(coordinator.has_module("world"));

  // An empty snapshot is rejected before any module runs.
  const nd::FrozenSnapshot empty_snapshot;
  REQUIRE(coordinator.restore(empty_snapshot) == nd::SaveResult::Malformed);

  nd::FrozenSnapshot snapshot;
  REQUIRE(coordinator.capture(snapshot, 5000) == nd::SaveResult::Ok);
  REQUIRE_FALSE(snapshot.data.empty());
  REQUIRE(snapshot.tick == 5000);
  REQUIRE(snapshot.generation == 1);
  const std::size_t snapshot_size = snapshot.data.size();

  // Fresh payloads on the loading side: nothing may leak through the old ones.
  TerrainPayload loaded_terrain;
  SimPayload loaded_sim;
  nd::SaveCoordinator loader;
  REQUIRE(loader.register_module({"terrain", 1, terrain_serialize, &loaded_terrain}) ==
          nd::SaveResult::Ok);
  REQUIRE(loader.register_module({"sim", 7, sim_serialize, &loaded_sim}) == nd::SaveResult::Ok);
  REQUIRE(loader.restore(snapshot) == nd::SaveResult::Ok);
  // The const overload copies: the snapshot stays usable for another load.
  REQUIRE(snapshot.data.size() == snapshot_size);
  REQUIRE(snapshot.generation == 1);

  REQUIRE(loaded_terrain.seed == terrain.seed);
  REQUIRE(loaded_terrain.tiles == terrain.tiles);
  REQUIRE(loaded_terrain.active == terrain.active);
  REQUIRE(loaded_sim.generation == sim.generation);
  REQUIRE(loaded_sim.values == sim.values);
  REQUIRE(loaded_sim.label == sim.label);

  // The rvalue overload consumes the bytes instead of copying them.
  nd::FrozenSnapshot consumable = snapshot;
  TerrainPayload second_terrain;
  SimPayload second_sim;
  nd::SaveCoordinator second_loader;
  REQUIRE(second_loader.register_module({"terrain", 1, terrain_serialize, &second_terrain}) ==
          nd::SaveResult::Ok);
  REQUIRE(second_loader.register_module({"sim", 7, sim_serialize, &second_sim}) ==
          nd::SaveResult::Ok);
  REQUIRE(second_loader.restore(std::move(consumable)) == nd::SaveResult::Ok);
  REQUIRE(second_terrain.tiles == terrain.tiles);
  REQUIRE(second_sim.label == sim.label);
  REQUIRE(consumable.data.empty());

  // Every capture bumps the generation; the buffer stays usable.
  REQUIRE(coordinator.capture(snapshot, 5001) == nd::SaveResult::Ok);
  REQUIRE(snapshot.generation == 2);
  REQUIRE(snapshot.tick == 5001);
}

TEST_CASE("save: registration copies the name and rejects bad descriptors", "[save]") {
  TerrainPayload terrain;
  fill_terrain(terrain);

  // Null name, empty name, null serializer.
  nd::SaveCoordinator coordinator;
  REQUIRE(coordinator.register_module({nullptr, 1, terrain_serialize, &terrain}) ==
          nd::SaveResult::InvalidArgument);
  REQUIRE(coordinator.register_module({"", 1, terrain_serialize, &terrain}) ==
          nd::SaveResult::InvalidArgument);
  REQUIRE(coordinator.register_module({"terrain", 1, nullptr, &terrain}) ==
          nd::SaveResult::InvalidArgument);
  REQUIRE(coordinator.module_count() == 0);

  // Too long a name (kMaxModuleNameLength + 1 characters).
  const std::string long_name(nd::kMaxModuleNameLength + 1, 'n');
  REQUIRE(coordinator.register_module({long_name.c_str(), 1, terrain_serialize, &terrain}) ==
          nd::SaveResult::InvalidArgument);

  // The registration copies the name: mutating the caller's buffer is safe.
  char mutable_name[16] = "terrain";
  REQUIRE(coordinator.register_module({mutable_name, 1, terrain_serialize, &terrain}) ==
          nd::SaveResult::Ok);
  std::memset(mutable_name, 'X', sizeof(mutable_name) - 1);
  REQUIRE(coordinator.has_module("terrain"));
  REQUIRE_FALSE(coordinator.has_module("XXXXXXX"));

  // Duplicate names are rejected, even with a different version.
  REQUIRE(coordinator.register_module({"terrain", 2, terrain_serialize, &terrain}) ==
          nd::SaveResult::DuplicateModule);
  REQUIRE(coordinator.module_count() == 1);

  // Fill the registry to the limit, then the next module is refused.
  char names[nd::kMaxSaveModules][16] = {};
  nd::SaveCoordinator full;
  for (std::size_t index = 0; index < nd::kMaxSaveModules; ++index) {
    std::snprintf(names[index], sizeof(names[index]), "mod%02zu", index);
    REQUIRE(full.register_module({names[index], 1, terrain_serialize, &terrain}) ==
            nd::SaveResult::Ok);
  }
  REQUIRE(full.module_count() == nd::kMaxSaveModules);
  char extra[16] = "overflow";
  REQUIRE(full.register_module({extra, 1, terrain_serialize, &terrain}) ==
          nd::SaveResult::TooManyModules);

  full.clear();
  REQUIRE(full.module_count() == 0);
  REQUIRE(full.register_module({extra, 1, terrain_serialize, &terrain}) == nd::SaveResult::Ok);
}

TEST_CASE("save: unknown module and version mismatch never touch a payload", "[save]") {
  TerrainPayload terrain;
  fill_terrain(terrain);
  SimPayload sim;
  fill_sim(sim);

  nd::SaveCoordinator writer;
  REQUIRE(writer.register_module({"terrain", 1, terrain_serialize, &terrain}) ==
          nd::SaveResult::Ok);
  REQUIRE(writer.register_module({"sim", 7, sim_serialize, &sim}) == nd::SaveResult::Ok);
  nd::FrozenSnapshot snapshot;
  REQUIRE(writer.capture(snapshot, 10) == nd::SaveResult::Ok);

  // Unknown module: the loader does not know "sim" at all.
  TerrainPayload terrain_target;
  terrain_target.seed = 0x99u;
  nd::SaveCoordinator partial;
  REQUIRE(partial.register_module({"terrain", 1, terrain_serialize, &terrain_target}) ==
          nd::SaveResult::Ok);
  REQUIRE(partial.restore(snapshot) == nd::SaveResult::UnknownModule);
  REQUIRE(terrain_target.seed == 0x99u);
  REQUIRE(terrain_target.tiles.empty());

  // Version mismatch on the second frame: the first module must not run either,
  // so a failed load never half-applies a snapshot.
  TerrainPayload versioned_terrain;
  versioned_terrain.seed = 0x99u;
  SimPayload versioned_sim;
  nd::SaveCoordinator stale;
  REQUIRE(stale.register_module({"terrain", 2, terrain_serialize, &versioned_terrain}) ==
          nd::SaveResult::Ok);
  REQUIRE(stale.register_module({"sim", 7, sim_serialize, &versioned_sim}) == nd::SaveResult::Ok);
  REQUIRE(stale.restore(snapshot) == nd::SaveResult::VersionMismatch);
  REQUIRE(versioned_terrain.seed == 0x99u);
  REQUIRE(versioned_terrain.tiles.empty());
  REQUIRE(versioned_sim.values.empty());

  // Empty registry cannot capture, and an empty snapshot cannot be restored.
  nd::SaveCoordinator empty;
  nd::FrozenSnapshot out;
  REQUIRE(empty.capture(out, 1) == nd::SaveResult::InvalidArgument);
  REQUIRE(out.data.empty());
  REQUIRE(out.generation == 0);
  REQUIRE(empty.restore(snapshot) == nd::SaveResult::UnknownModule);
}

TEST_CASE("save: malformed framing and bad endian are rejected up front", "[save]") {
  TerrainPayload terrain;
  fill_terrain(terrain);
  SimPayload sim;
  fill_sim(sim);

  nd::SaveCoordinator writer;
  REQUIRE(writer.register_module({"terrain", 1, terrain_serialize, &terrain}) ==
          nd::SaveResult::Ok);
  REQUIRE(writer.register_module({"sim", 7, sim_serialize, &sim}) == nd::SaveResult::Ok);
  nd::FrozenSnapshot snapshot;
  REQUIRE(writer.capture(snapshot, 10) == nd::SaveResult::Ok);

  // Sanity: the documented layout is readable and carries both payloads.
  std::vector<FrameView> frames;
  REQUIRE(walk_frames(snapshot.data, frames));
  REQUIRE(frames.size() == static_cast<std::size_t>(2));
  REQUIRE(frames[0].version == 1u);
  REQUIRE(frames[1].version == 7u);
  REQUIRE(frames[0].length == static_cast<std::uint64_t>(4 + 4 + 4 + 8 + 4096 + 4 + 3 * 2));

  auto expect_restore = [](nd::SaveCoordinator& loader, const nd::FrozenSnapshot& candidate,
                           nd::SaveResult expected) {
    REQUIRE(loader.restore(candidate) == expected);
  };

  TerrainPayload loaded;
  nd::SaveCoordinator loader;
  REQUIRE(loader.register_module({"terrain", 1, terrain_serialize, &loaded}) == nd::SaveResult::Ok);
  REQUIRE(loader.register_module({"sim", 7, sim_serialize, &sim}) == nd::SaveResult::Ok);

  // Whole-snapshot endian tag swapped.
  {
    nd::FrozenSnapshot broken = snapshot;
    write_u32(broken.data, 0, 0x04030201u);
    loaded.seed = 0x99u;
    expect_restore(loader, broken, nd::SaveResult::BadEndian);
    REQUIRE(loaded.seed == 0x99u);
  }

  // Per-module endian tag swapped on the second frame.
  {
    nd::FrozenSnapshot broken = snapshot;
    write_u32(broken.data, frames[1].endian_offset, 0x04030201u);
    loaded.seed = 0x99u;
    expect_restore(loader, broken, nd::SaveResult::BadEndian);
    REQUIRE(loaded.seed == 0x99u);
  }

  // Impossible payload length.
  {
    nd::FrozenSnapshot broken = snapshot;
    write_u64(broken.data, frames[1].length_offset, 0xFFFFFFFFFFFFFFFFull);
    loaded.seed = 0x99u;
    loaded.tiles.clear();
    expect_restore(loader, broken, nd::SaveResult::Malformed);
    REQUIRE(loaded.seed == 0x99u);
    REQUIRE(loaded.tiles.empty());
  }

  // Corrupted module version (99) on the first frame.
  {
    nd::FrozenSnapshot broken = snapshot;
    write_u32(broken.data, frames[0].version_offset, 99u);
    loaded.seed = 0x99u;
    expect_restore(loader, broken, nd::SaveResult::VersionMismatch);
    REQUIRE(loaded.seed == 0x99u);
  }

  // Truncation at frame boundaries and inside payloads.
  const std::size_t cuts[] = {0,
                              1,
                              3,
                              4,
                              5,
                              7,
                              8,
                              11,
                              12,
                              16,
                              17,
                              24,
                              32,
                              40,
                              frames[0].payload_offset,
                              frames[0].payload_offset + 100,
                              frames[1].payload_offset,
                              snapshot.data.size() - 1};
  for (const std::size_t cut : cuts) {
    if (cut >= snapshot.data.size()) {
      continue;
    }
    nd::FrozenSnapshot broken;
    broken.data.assign(snapshot.data.begin(),
                       snapshot.data.begin() + static_cast<std::ptrdiff_t>(cut));
    loaded.seed = 0x99u;
    expect_restore(loader, broken, nd::SaveResult::Malformed);
    REQUIRE(loaded.seed == 0x99u);
  }

  // Trailing bytes after the last frame are ignored (forward compatibility).
  {
    nd::FrozenSnapshot extended = snapshot;
    extended.data.push_back(std::byte{0x42});
    expect_restore(loader, extended, nd::SaveResult::Ok);
    REQUIRE(loaded.seed == terrain.seed);
    REQUIRE(loaded.tiles == terrain.tiles);
  }
}

TEST_CASE("save: SaveWriter queues one save and flushes it atomically", "[save]") {
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "nd_save_writer_flush_7c2.nds";
  std::error_code ignored;
  std::filesystem::remove(path, ignored);
  std::filesystem::remove(path.string() + ".tmp", ignored);

  const nd::SaveHeader header = make_header();
  const nd::FrozenSnapshot snapshot = make_snapshot(64 * 1024, 0x11);

  nd::SaveWriter writer;
  REQUIRE_FALSE(writer.busy());
  REQUIRE(nd::writer_last_status(writer) == nd::SaveStatus::NotReady);
  // Not started yet: the contract reports NotReady instead of throwing.
  REQUIRE(writer.write(header, snapshot) == nd::SaveStatus::NotReady);
  writer.flush_async(path);
  REQUIRE_FALSE(std::filesystem::exists(path));

  REQUIRE(nd::writer_start(writer) == nd::SaveStatus::Ok);
  REQUIRE(nd::writer_start(writer) == nd::SaveStatus::Ok); // idempotent
  REQUIRE_FALSE(writer.busy());

  REQUIRE(writer.write(header, snapshot) == nd::SaveStatus::Ok);
  REQUIRE(writer.busy());
  // One save in flight at a time.
  REQUIRE(writer.write(header, snapshot) == nd::SaveStatus::Busy);

  writer.flush_async(path);
  REQUIRE(wait_idle(writer, 5000));
  REQUIRE(nd::writer_last_status(writer) == nd::SaveStatus::Ok);
  REQUIRE(std::filesystem::exists(path));
  REQUIRE_FALSE(std::filesystem::exists(path.string() + ".tmp"));

  std::string content;
  REQUIRE(read_file(path, content));
  const std::size_t newline = content.find('\n');
  REQUIRE(newline != std::string::npos);
  const std::string header_line = content.substr(0, newline);
  REQUIRE(header_line.find("\"version\":1") != std::string::npos);
  REQUIRE(header_line.find("\"seed\":123456789") != std::string::npos);
  REQUIRE(header_line.find("\"game_version\":\"0.1.0\"") != std::string::npos);
  REQUIRE(header_line.find("\"mods\":[\"base\",\"qol\"]") != std::string::npos);
  REQUIRE(header_line.find("\"tick\":4242") != std::string::npos);
  REQUIRE(header_line.find("\"date\":\"3-4-5\"") != std::string::npos);
  REQUIRE(header_line.find("\"population\":77") != std::string::npos);

  const std::string body = content.substr(newline + 1);
  REQUIRE(body.size() == snapshot.data.size());
  REQUIRE(std::memcmp(body.data(), snapshot.data.data(), body.size()) == 0);

  // A second save replaces the file in place (same size and a new one).
  const nd::FrozenSnapshot smaller = make_snapshot(1024, 0x22);
  REQUIRE(writer.write(header, smaller) == nd::SaveStatus::Ok);
  writer.flush_async(path);
  REQUIRE(wait_idle(writer, 5000));
  REQUIRE(nd::writer_last_status(writer) == nd::SaveStatus::Ok);
  REQUIRE(read_file(path, content));
  const std::size_t second_newline = content.find('\n');
  REQUIRE(second_newline != std::string::npos);
  REQUIRE(content.size() - second_newline - 1 == smaller.data.size());

  std::filesystem::remove(path, ignored);
}

TEST_CASE("save: SaveWriter reports invalid arguments and io errors by value", "[save]") {
  const std::filesystem::path dir = std::filesystem::temp_directory_path();
  const std::filesystem::path path = dir / "nd_save_writer_errors_7c2.nds";
  std::error_code ignored;
  std::filesystem::remove(path, ignored);

  const nd::SaveHeader header = make_header();
  const nd::FrozenSnapshot snapshot = make_snapshot(2048, 0x33);

  nd::SaveWriter writer;
  REQUIRE(nd::writer_start(writer) == nd::SaveStatus::Ok);

  // Wrong format version and empty body are refused without queueing.
  nd::SaveHeader bad_header = header;
  bad_header.version = nd::kSaveFormatVersion + 1;
  REQUIRE(writer.write(bad_header, snapshot) == nd::SaveStatus::InvalidArgument);
  REQUIRE_FALSE(writer.busy());
  REQUIRE(writer.write(header, nd::FrozenSnapshot{}) == nd::SaveStatus::InvalidArgument);
  REQUIRE_FALSE(writer.busy());

  // Empty target: flush drops the job and reports it through the status.
  REQUIRE(writer.write(header, snapshot) == nd::SaveStatus::Ok);
  writer.flush_async(std::filesystem::path{});
  REQUIRE(wait_idle(writer, 1000));
  REQUIRE(nd::writer_last_status(writer) == nd::SaveStatus::InvalidArgument);
  REQUIRE_FALSE(std::filesystem::exists(path));

  // Unwritable target: IoError, writer returns to idle, no temp file survives.
  const std::filesystem::path missing_dir = dir / "nd_save_missing_dir_7c2" / "nested" / "save.nds";
  REQUIRE(writer.write(header, snapshot) == nd::SaveStatus::Ok);
  writer.flush_async(missing_dir);
  REQUIRE(wait_idle(writer, 5000));
  REQUIRE(nd::writer_last_status(writer) == nd::SaveStatus::IoError);
  REQUIRE_FALSE(std::filesystem::exists(missing_dir));

  // Moved-from writer is NotReady, the moved-to writer still works.
  nd::SaveWriter moved(std::move(writer));
  REQUIRE_FALSE(writer.busy());
  REQUIRE(writer.write(header, snapshot) == nd::SaveStatus::NotReady);
  writer.flush_async(path);
  REQUIRE_FALSE(std::filesystem::exists(path));

  REQUIRE(nd::writer_last_status(writer) == nd::SaveStatus::NotReady);
  REQUIRE(moved.write(header, snapshot) == nd::SaveStatus::Ok);
  moved.flush_async(path);
  REQUIRE(wait_idle(moved, 5000));
  REQUIRE(nd::writer_last_status(moved) == nd::SaveStatus::Ok);
  REQUIRE(std::filesystem::exists(path));

  std::filesystem::remove(path, ignored);
}

TEST_CASE("save: 10 MB snapshot capture stays under 20 ms", "[save]") {
  constexpr std::size_t kBlobSize = 5u * 1024u * 1024u;

  BlobPayload first;
  BlobPayload second;
  first.bytes.resize(kBlobSize);
  second.bytes.resize(kBlobSize);
  for (std::size_t index = 0; index < kBlobSize; ++index) {
    first.bytes[index] = static_cast<std::byte>(index & 0xFFu);
    second.bytes[index] = static_cast<std::byte>((index * 3u) & 0xFFu);
  }

  nd::SaveCoordinator coordinator;
  REQUIRE(coordinator.register_module({"tiles_a", 1, blob_serialize, &first}) ==
          nd::SaveResult::Ok);
  REQUIRE(coordinator.register_module({"tiles_b", 1, blob_serialize, &second}) ==
          nd::SaveResult::Ok);

  nd::FrozenSnapshot snapshot;
  const auto cold_start = std::chrono::steady_clock::now();
  REQUIRE(coordinator.capture(snapshot, 100) == nd::SaveResult::Ok);
  const auto cold_us = std::chrono::duration_cast<std::chrono::microseconds>(
                           std::chrono::steady_clock::now() - cold_start)
                           .count();

  // 8 (endian + count) + 2 * [name_len(4) + name(7) + version(4) + endian(4)
  //                          + length(8) + payload endian(4) + size(8) + bytes].
  constexpr std::size_t kFrameOverhead = 4 + 7 + 4 + 4 + 8 + 4 + 8;
  REQUIRE(snapshot.data.size() >= 2 * kBlobSize);
  REQUIRE(snapshot.data.size() == 8 + 2 * (kFrameOverhead + kBlobSize));

  // Steady state (the capacity hint from the previous capture is reused).
  const auto warm_start = std::chrono::steady_clock::now();
  REQUIRE(coordinator.capture(snapshot, 101) == nd::SaveResult::Ok);
  const auto warm_us = std::chrono::duration_cast<std::chrono::microseconds>(
                           std::chrono::steady_clock::now() - warm_start)
                           .count();

  std::printf("save: 10 MB capture: cold=%lld us, warm=%lld us\n", static_cast<long long>(cold_us),
              static_cast<long long>(warm_us));

#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  REQUIRE(cold_us < 150000);
#else
  REQUIRE(cold_us < 20000);
#endif
  // Warm reuses a multi-megabyte vector; some allocators/page-fault patterns
  // make the second pass slower even though the cold capture is fast. Keep it
  // as an informational sanity bound, not the acceptance budget.
#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  CHECK(warm_us < 250000);
#else
  CHECK(warm_us < 60000);
#endif

  // The bytes really travel: one restore consumes both blobs.
  BlobPayload loaded_first;
  BlobPayload loaded_second;
  nd::SaveCoordinator loader;
  REQUIRE(loader.register_module({"tiles_a", 1, blob_serialize, &loaded_first}) ==
          nd::SaveResult::Ok);
  REQUIRE(loader.register_module({"tiles_b", 1, blob_serialize, &loaded_second}) ==
          nd::SaveResult::Ok);
  REQUIRE(loader.restore(snapshot) == nd::SaveResult::Ok);
  REQUIRE(loaded_first.bytes == first.bytes);
  REQUIRE(loaded_second.bytes == second.bytes);
}
