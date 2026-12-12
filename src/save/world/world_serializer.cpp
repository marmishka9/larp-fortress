// src/save/world/world_serializer.cpp — world tile payload serialization
// (M3-SAVE-01).
//
// Zone: src/save/world/** (AGENTS.md §2). Format and guarantees are documented
// in world_serializer.hpp. Only the public contracts (Archive, World, Chunk)
// are used, so this target has no dependency on src/world/** internals.

#include "world_serializer.hpp"

#include <cstddef>
#include <cstring>
#include <fstream>
#include <limits>
#include <system_error>
#include <utility>
#include <vector>

namespace nd {

namespace {

// Number of chunks needed to cover `extent` tiles, rounded up.
int chunk_dim(std::int16_t extent) noexcept {
  if (extent <= 0) {
    return 0;
  }
  return (static_cast<int>(extent) + Chunk::SIZE - 1) / Chunk::SIZE;
}

std::uint64_t chunk_count_of(Vec3i size) noexcept {
  const auto cx = static_cast<std::uint64_t>(chunk_dim(size.x));
  const auto cy = static_cast<std::uint64_t>(chunk_dim(size.y));
  const auto cz = static_cast<std::uint64_t>(chunk_dim(size.z));
  return cx * cy * cz;
}

void write_magic(Archive& archive) {
  char magic[kWorldMagicSize];
  std::memcpy(magic, kWorldMagic, kWorldMagicSize);
  archive.bytes(magic, kWorldMagicSize);
}

bool read_magic(Archive& archive) {
  char magic[kWorldMagicSize];
  archive.bytes(magic, kWorldMagicSize);
  return archive.ok() && std::memcmp(magic, kWorldMagic, kWorldMagicSize) == 0;
}

void write_active(Archive& archive, const std::vector<std::uint16_t>& list) {
  auto count = static_cast<std::uint32_t>(list.size());
  archive.field(count);
  if (count != 0) {
    // Archive only reads the buffer while writing; the cast drops const so the
    // shared bytes() signature can be reused for a bulk append.
    archive.bytes(const_cast<std::uint16_t*>(list.data()), count * sizeof(std::uint16_t));
  }
}

bool read_active(Archive& archive, std::vector<std::uint16_t>& list) {
  std::uint32_t count = 0;
  archive.field(count);
  if (!archive.ok() || count > static_cast<std::uint32_t>(Chunk::TILE_COUNT)) {
    return false;
  }
  list.resize(count);
  if (count == 0) {
    return true;
  }
  archive.bytes(list.data(), count * sizeof(std::uint16_t));
  if (!archive.ok()) {
    return false;
  }
  for (std::uint16_t value : list) {
    if (value >= Chunk::TILE_COUNT) {
      return false;
    }
  }
  return true;
}

void set_error(std::string* error, const char* message) {
  if (error != nullptr) {
    *error = message;
  }
}

} // namespace

bool WorldSerializer::serialize(Archive& archive, World& world) {
  if (archive.failed || !archive.writing) {
    return false;
  }

  write_magic(archive);
  std::uint32_t endian = kArchiveEndianTag;
  archive.field(endian);
  std::uint32_t version = kWorldPayloadVersion;
  archive.field(version);
  archive.field(world.size.x);
  archive.field(world.size.y);
  archive.field(world.size.z);

  const std::uint64_t chunk_count = chunk_count_of(world.size);
  if (chunk_count > static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max())) {
    return false;
  }
  auto stored_count = static_cast<std::uint32_t>(chunk_count);
  archive.field(stored_count);

  const int chunks_x = chunk_dim(world.size.x);
  const int chunks_y = chunk_dim(world.size.y);
  const int chunks_z = chunk_dim(world.size.z);

  for (int z = 0; z < chunks_z; ++z) {
    for (int y = 0; y < chunks_y; ++y) {
      for (int x = 0; x < chunks_x; ++x) {
        ChunkPos pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                     static_cast<std::int16_t>(z)};
        Chunk* chunk = world.chunk(pos);
        if (chunk == nullptr) {
          return false;
        }
        archive.field(pos.x);
        archive.field(pos.y);
        archive.field(pos.z);
        archive.bytes(chunk->tiles.data(), sizeof(Tile) * Chunk::TILE_COUNT);
        archive.field(chunk->flags);
        archive.field(chunk->version);
        write_active(archive, chunk->fluid_active);
        write_active(archive, chunk->temp_active);
        write_active(archive, chunk->gas_active);
        if (!archive.ok()) {
          return false;
        }
      }
    }
  }

  return archive.ok();
}

bool WorldSerializer::deserialize(Archive& archive, World& world) {
  if (archive.failed || archive.writing) {
    return false;
  }
  if (!read_magic(archive)) {
    return false;
  }

  std::uint32_t endian = 0;
  archive.field(endian);
  if (!archive.ok() || endian != kArchiveEndianTag) {
    return false;
  }
  std::uint32_t version = 0;
  archive.field(version);
  if (!archive.ok() || version != kWorldPayloadVersion) {
    return false;
  }

  Vec3i size{};
  archive.field(size.x);
  archive.field(size.y);
  archive.field(size.z);
  if (!archive.ok() || size.x < 0 || size.y < 0 || size.z < 0) {
    return false;
  }

  std::uint32_t chunk_count = 0;
  archive.field(chunk_count);
  if (!archive.ok() || chunk_count_of(size) != chunk_count) {
    return false;
  }

  // Stage in a temporary world so a structurally invalid payload never leaves
  // the caller with a half-loaded grid.
  World staged;
  staged.size = size;

  const int chunks_x = chunk_dim(size.x);
  const int chunks_y = chunk_dim(size.y);
  const int chunks_z = chunk_dim(size.z);

  for (int z = 0; z < chunks_z; ++z) {
    for (int y = 0; y < chunks_y; ++y) {
      for (int x = 0; x < chunks_x; ++x) {
        const ChunkPos expected{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                                static_cast<std::int16_t>(z)};
        std::int16_t px = 0;
        std::int16_t py = 0;
        std::int16_t pz = 0;
        archive.field(px);
        archive.field(py);
        archive.field(pz);
        if (!archive.ok() || px != expected.x || py != expected.y || pz != expected.z) {
          return false;
        }
        Chunk* chunk = staged.chunk(expected);
        if (chunk == nullptr) {
          return false;
        }
        archive.bytes(chunk->tiles.data(), sizeof(Tile) * Chunk::TILE_COUNT);
        archive.field(chunk->flags);
        archive.field(chunk->version);
        if (!archive.ok()) {
          return false;
        }
        if (!read_active(archive, chunk->fluid_active) ||
            !read_active(archive, chunk->temp_active) ||
            !read_active(archive, chunk->gas_active)) {
          return false;
        }
      }
    }
  }

  if (!archive.ok()) {
    return false;
  }
  world = std::move(staged);
  return true;
}

bool save_world_file(const std::filesystem::path& path, World& world, std::string* error) {
  if (path.empty()) {
    set_error(error, "empty save path");
    return false;
  }

  Archive archive;
  archive.writing = true;
  if (!WorldSerializer::serialize(archive, world)) {
    set_error(error, "world serialization failed");
    return false;
  }

  std::filesystem::path temp = path;
  temp += ".tmp";

  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    if (!out) {
      set_error(error, "cannot open temporary file for writing");
      return false;
    }
    if (!archive.storage.empty()) {
      out.write(reinterpret_cast<const char*>(archive.storage.data()),
                static_cast<std::streamsize>(archive.storage.size()));
    }
    out.close();
    if (!out) {
      std::error_code ignored;
      std::filesystem::remove(temp, ignored);
      set_error(error, "write failed");
      return false;
    }
  }

  std::error_code code;
  std::filesystem::rename(temp, path, code);
  if (code) {
    // Windows refuses to replace an existing file with rename; retry after
    // removing the old target so the new bytes still win.
    std::error_code remove_code;
    std::filesystem::remove(path, remove_code);
    std::filesystem::rename(temp, path, code);
  }
  if (code) {
    std::error_code ignored;
    std::filesystem::remove(temp, ignored);
    set_error(error, "atomic rename failed");
    return false;
  }
  return true;
}

bool load_world_file(const std::filesystem::path& path, World& world, std::string* error) {
  if (path.empty()) {
    set_error(error, "empty save path");
    return false;
  }

  std::ifstream in(path, std::ios::binary | std::ios::ate);
  if (!in) {
    set_error(error, "cannot open save file");
    return false;
  }
  const std::streamoff length = in.tellg();
  if (length <= 0) {
    set_error(error, "empty or unreadable save file");
    return false;
  }

  std::vector<std::byte> bytes(static_cast<std::size_t>(length));
  in.seekg(0, std::ios::beg);
  in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  if (!in) {
    set_error(error, "read failed");
    return false;
  }

  Archive archive;
  archive.writing = false;
  archive.storage = std::move(bytes);
  archive.position = 0;
  if (!WorldSerializer::deserialize(archive, world)) {
    set_error(error, "invalid or corrupt world save");
    return false;
  }
  return true;
}

} // namespace nd
