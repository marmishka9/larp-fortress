#pragma once

// ---------------------------------------------------------------------------
// src/save/world/world_serializer.hpp — world tile payload serialization
// (M3-SAVE-01).
//
// Zone: src/save/world/** (AGENTS.md §2).
//
// The payload is the world module's half of a save (docs/ARCHITECTURE.md §14):
// the save coordinator only calls serialize()/deserialize() and never touches
// World's private storage. Serialization goes through the public
// contracts/world.hpp API (World::size, World::chunk), so this zone does not
// include src/world/**.
//
// Format v1 (all integers are native, see the endian tag):
//   char[8]   magic "NDWRLD01"
//   u32       endian tag (kArchiveEndianTag); a byte-swapped value is rejected
//   u32       payload version (kWorldPayloadVersion)
//   i16 x3    world size in tiles (x, y, z)
//   u32       chunk count (must equal ceil(size/16) over all axes)
//   chunk[chunk count], in z-major / y / x order (x fastest):
//     i16 x3  chunk position (validated against the loop index)
//     Tile[4096] raw tiles, 16 bytes each (layout is part of the contract)
//     u16     chunk flags (kChunkFlag*)
//     u32     chunk version
//     u32 n; u16[n]  fluid_active
//     u32 n; u16[n]  temp_active
//     u32 n; u16[n]  gas_active
//
// Any structural error (short read, bad magic/endian/version, size vs chunk
// count mismatch, out-of-range chunk position or active index) makes
// deserialize() return false and leaves the target World untouched: the data
// is staged in a temporary World and moved in only on success.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

#include "contracts/core.hpp"
#include "contracts/world.hpp"

namespace nd {

inline constexpr std::uint32_t kWorldPayloadVersion = 1;
inline constexpr char kWorldMagic[8] = {'N', 'D', 'W', 'R', 'L', 'D', '0', '1'};
inline constexpr std::size_t kWorldMagicSize = sizeof(kWorldMagic);

// Symmetric world payload codec. `archive.writing` selects the direction.
struct WorldSerializer {
  static bool serialize(Archive& archive, World& world);
  static bool deserialize(Archive& archive, World& world);
};

// Atomically writes a world payload: the bytes are written to
// `<path>.tmp` in the same directory, flushed, then renamed over `path`.
// Failures are reported by value; `error`, when non-null, receives a short
// reason and the on-disk target is left untouched.
bool save_world_file(const std::filesystem::path& path, World& world,
                     std::string* error = nullptr);

// Reads a file produced by save_world_file(). On failure returns false and,
// when `error` is non-null, stores a short reason. `world` is only modified on
// success.
bool load_world_file(const std::filesystem::path& path, World& world,
                     std::string* error = nullptr);

} // namespace nd
