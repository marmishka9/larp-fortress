#pragma once

// ---------------------------------------------------------------------------
// contracts/save.hpp
// Stability: PROVISIONAL (docs/CONTRACTS.md §1.1).
//
// Snapshot-based saves (ADR-0010). Each module implements
// serialize(Archive&) in its own zone; save never touches private module
// fields. The snapshot is built at the tick barrier (incrementally), then an
// IO thread only compresses and writes.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "contracts/core.hpp"

namespace nd {

inline constexpr std::uint32_t kSaveFormatVersion = 1;

// Header is JSON on disk (docs/ARCHITECTURE.md §14). Strings exist only here,
// at the file boundary. `date` is the in-game date string ("year-month-day").
struct SaveHeader {
  std::uint32_t version = kSaveFormatVersion;
  std::uint64_t seed = 0;
  std::string game_version;
  std::string defs_hash;  // hash of the loaded def set; mismatch => warning
  std::vector<std::string> mods;  // ordered load list
  Tick tick = 0;
  std::string date;           // in-game date, boundary only
  std::uint32_t population = 0;
};

// Immutable byte image of the simulation at `tick`. `data` is owned by the
// producer; the IO thread receives a stable reference and never reads World.
struct FrozenSnapshot {
  std::vector<std::byte> data;
  Tick tick = 0;
  std::uint32_t generation = 0;  // bumped on every frozen snapshot
};

// A module's serialization entry point, registered with the save coordinator
// (implemented in src/save). `owner` is borrowed and must outlive the save
// operation. serialize() must write and read its fields symmetrically and
// append its own version byte.
struct ModuleSerializer {
  const char* module_name = nullptr;
  void (*serialize)(Archive& archive, void* owner) = nullptr;
  void* owner = nullptr;
};

// Writes header + snapshot asynchronously and replaces the target file
// atomically. At most one save may be in flight; a second call while writing
// returns and leaves the first one running (callers poll for completion).
struct SaveWriter {
  void write(const SaveHeader& header, const FrozenSnapshot& snapshot);
  void flush_async(std::filesystem::path path);
};

}  // namespace nd
