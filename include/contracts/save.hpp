#pragma once

// ---------------------------------------------------------------------------
// contracts/save.hpp
// Stability: PROVISIONAL (docs/CONTRACTS.md §1.1).
//
// Snapshot-based saves (ADR-0010). Each module implements
// serialize(Archive&) in its own zone; save never touches private module
// fields. The snapshot is built at the tick barrier (incrementally), then an
// IO thread only compresses and writes.
//
// SaveWriter owns its thread/queue/state through an opaque Impl handle; the
// public API reports failures as SaveStatus values (no exceptions in the tick).
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "contracts/core.hpp"

namespace nd {

inline constexpr std::uint32_t kSaveFormatVersion = 1;

// Result of a save request. One save is in flight at a time.
enum class SaveStatus : std::uint8_t {
  Ok = 0,              // accepted and/or completed
  Busy = 1,            // another save is already in flight
  InvalidArgument = 2, // null header/snapshot, empty path, bad version
  IoError = 3,         // open/write/rename failed (detail in the module log)
  NotReady = 4,        // writer not initialised yet
};

// Header is JSON on disk (docs/ARCHITECTURE.md §14). Strings exist only here,
// at the file boundary. `date` is the in-game date string ("year-month-day").
struct SaveHeader {
  std::uint32_t version = kSaveFormatVersion;
  std::uint64_t seed = 0;
  std::string game_version;
  std::string defs_hash;         // hash of the loaded def set; mismatch => warning
  std::vector<std::string> mods; // ordered load list
  Tick tick = 0;
  std::string date; // in-game date, boundary only
  std::uint32_t population = 0;
};

// Immutable byte image of the simulation at `tick`. `data` is owned by the
// producer; the IO thread receives a stable reference and never reads World.
struct FrozenSnapshot {
  std::vector<std::byte> data;
  Tick tick = 0;
  std::uint32_t generation = 0; // bumped on every frozen snapshot
};

// A module's serialization descriptor registered with the save coordinator
// (implemented in src/save).
//
//   * `name` — stable module id ("world", "sim", ...), boundary/debug only;
//   * `version` — the module payload format version; a loader refuses a
//     payload whose version it does not understand;
//   * `serialize` — entry point that writes/reads the payload symmetrically
//     and appends its own version byte (Archive is in core.hpp);
//   * `payload` — borrowed owner pointer passed back to `serialize`; must
//     outlive the save/load operation.
struct ModuleSerializer {
  const char* name = nullptr;
  std::uint32_t version = 0;
  void (*serialize)(Archive& archive, void* payload) = nullptr;
  void* payload = nullptr;
};

// Asynchronous writer. `write()` validates and queues a snapshot; `busy()`
// reports whether a previous write is still in flight (poll instead of
// blocking). `flush_async()` hands the queued bytes to the IO thread and
// replaces the target file atomically. State lives behind `impl`.
struct SaveWriter {
  struct Impl;
  Impl* impl = nullptr;

  SaveWriter() noexcept = default;
  ~SaveWriter();
  SaveWriter(const SaveWriter&) = delete;
  SaveWriter& operator=(const SaveWriter&) = delete;
  SaveWriter(SaveWriter&& other) noexcept;
  SaveWriter& operator=(SaveWriter&& other) noexcept;

  SaveStatus write(const SaveHeader& header, const FrozenSnapshot& snapshot);
  bool busy() const noexcept;
  void flush_async(std::filesystem::path path);
};

} // namespace nd
