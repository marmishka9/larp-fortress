#pragma once

// ---------------------------------------------------------------------------
// src/save/save.hpp — save module umbrella header (M3-SAVE-02).
// Zone: src/save/** (AGENTS.md §2).
//
// contracts/save.hpp freezes the data types (SaveHeader, FrozenSnapshot,
// ModuleSerializer, SaveWriter) but not the coordinator that glues them
// together. SaveCoordinator lives here because it is module-owned glue:
//
//   * registration — copies the ModuleSerializer descriptor, keeps the payload
//     pointer borrowed (the caller owns it and keeps it alive);
//   * capture — at the tick barrier, serializes every registered module into
//     one FrozenSnapshot; the IO thread then owns a stable byte buffer;
//   * restore — validates the whole frame list BEFORE calling any module, then
//     runs the module serializers in payload order.
//
// FrozenSnapshot body format (all integers native, see kArchiveEndianTag):
//
//   u32  endian tag (kArchiveEndianTag)      — whole-snapshot byte order
//   u32  module count (1..kMaxSaveModules)
//   module[module count], in registration order:
//     u32   name length (1..kMaxModuleNameLength)
//     byte  name[name length]                — stable module id ("world", ...)
//     u32   payload version                  — ModuleSerializer::version
//     u32   endian tag (kArchiveEndianTag)   — per-payload byte order
//     u64   payload length in bytes
//     byte  payload[payload length]          — opaque; only the module reads it
//
// Guarantees:
//   * a failed capture leaves the output snapshot untouched (staged locally);
//   * a restore whose framing is broken (short read, impossible length,
//     duplicate module, bad tag) touches no module payload at all;
//   * an unknown module name or a version mismatch is reported before any
//     module is called, so a mismatch never half-loads the simulation;
//   * a module that consumes fewer bytes than its payload (an older reader of a
//     newer payload) skips the trailing bytes; one that consumes more is an
//     error (SerializeFailed).
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "contracts/save.hpp"

namespace nd {

// Registration limits. Values are part of the snapshot format: raise them only
// together with the format version.
inline constexpr std::size_t kMaxSaveModules = 64;
inline constexpr std::size_t kMaxModuleNameLength = 64;

// Result of a coordinator operation (registration, capture, restore).
// SaveWriter keeps the contract's SaveStatus; this enum is the module-owned
// diagnostic surface and never escapes across the contract boundary.
enum class SaveResult : std::uint8_t {
  Ok = 0,              // accepted and/or completed
  InvalidArgument = 1, // null/empty name or serialize(), empty registry/snapshot
  DuplicateModule = 2, // the same module name registered twice
  TooManyModules = 3,  // kMaxSaveModules exceeded
  UnknownModule = 4,   // payload names a module this coordinator does not know
  VersionMismatch = 5, // payload version differs from the registered version
  BadEndian = 6,       // byte-swapped endian tag
  Malformed = 7,       // short read, impossible length, duplicate frame
  SerializeFailed = 8, // a module serializer rejected its own data
};

const char* save_result_to_string(SaveResult result) noexcept;

// Owns the registration list and turns it into a FrozenSnapshot / back.
//
// Not thread-safe: register on the simulation thread before the barrier,
// capture at the barrier, restore on the load thread that owns the payloads.
// The coordinator does not own module payloads.
class SaveCoordinator {
public:
  SaveCoordinator() = default;
  SaveCoordinator(const SaveCoordinator&) = delete;
  SaveCoordinator& operator=(const SaveCoordinator&) = delete;

  // Copies the descriptor: `name` may be a temporary buffer, `payload` stays
  // borrowed. A registered module keeps its version until clear().
  SaveResult register_module(const ModuleSerializer& serializer);

  // Drops every registration (used by tests and by a fresh game session).
  void clear() noexcept;

  std::size_t module_count() const noexcept {
    return modules_.size();
  }

  bool has_module(std::string_view name) const noexcept {
    return find(name) != nullptr;
  }

  // Barrier entry point: serializes every registered module into `out`.
  // `out` is modified only on Ok; generation is bumped on every capture.
  SaveResult capture(FrozenSnapshot& out, Tick tick);

  // Load: framing and versions are validated up front, then modules run in
  // payload order. The const overload copies the byte buffer, the rvalue
  // overload moves it (preferred for a freshly read save file).
  SaveResult restore(const FrozenSnapshot& snapshot);
  SaveResult restore(FrozenSnapshot&& snapshot);

  std::uint32_t last_generation() const noexcept {
    return generation_;
  }

private:
  struct Entry {
    std::string name;
    std::uint32_t version = 0;
    void (*serialize)(Archive& archive, void* payload) = nullptr;
    void* payload = nullptr;
  };

  const Entry* find(std::string_view name) const noexcept;
  SaveResult restore_archive(Archive& archive);

  std::vector<Entry> modules_;
  std::uint32_t generation_ = 0;
  std::size_t capacity_hint_ = 0; // previous snapshot capacity; avoids regrowth
};

// Starts the SaveWriter IO thread (module extension, not part of
// contracts/save.hpp). Until this succeeds every write() returns NotReady.
// Idempotent; a second call on a started writer returns Ok.
SaveStatus writer_start(SaveWriter& writer) noexcept;

// Last status reported by the IO thread / by write() / by flush_async().
// Poll this together with busy() to learn why a flush did not produce a file.
SaveStatus writer_last_status(const SaveWriter& writer) noexcept;

// Text header (JSON, one line, no trailing newline). Public so tests and the
// load path can inspect a save header without duplicating the field order.
std::string save_header_json(const SaveHeader& header);

// Registers the module in the umbrella registry. Called from register_all().
void register_save();

} // namespace nd
