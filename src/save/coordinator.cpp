// src/save/coordinator.cpp — SaveCoordinator (M3-SAVE-02).
//
// Zone: src/save/** (AGENTS.md §2). The snapshot frame layout and the
// transaction guarantees are documented in save.hpp. This file only uses the
// frozen contracts: Archive (contracts/core.hpp) and ModuleSerializer
// (contracts/save.hpp).

#include "save.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nd {

const char* save_result_to_string(SaveResult result) noexcept {
  switch (result) {
  case SaveResult::Ok:
    return "ok";
  case SaveResult::InvalidArgument:
    return "invalid argument";
  case SaveResult::DuplicateModule:
    return "duplicate module";
  case SaveResult::TooManyModules:
    return "too many modules";
  case SaveResult::UnknownModule:
    return "unknown module";
  case SaveResult::VersionMismatch:
    return "version mismatch";
  case SaveResult::BadEndian:
    return "bad endian tag";
  case SaveResult::Malformed:
    return "malformed snapshot";
  case SaveResult::SerializeFailed:
    return "module serialization failed";
  }
  return "unknown result";
}

const SaveCoordinator::Entry* SaveCoordinator::find(std::string_view name) const noexcept {
  for (const Entry& entry : modules_) {
    if (std::string_view(entry.name) == name) {
      return &entry;
    }
  }
  return nullptr;
}

SaveResult SaveCoordinator::register_module(const ModuleSerializer& serializer) {
  if (serializer.name == nullptr || serializer.serialize == nullptr) {
    return SaveResult::InvalidArgument;
  }
  const std::size_t name_length = std::strlen(serializer.name);
  if (name_length == 0 || name_length > kMaxModuleNameLength) {
    return SaveResult::InvalidArgument;
  }
  if (modules_.size() >= kMaxSaveModules) {
    return SaveResult::TooManyModules;
  }
  const std::string_view name(serializer.name, name_length);
  if (find(name) != nullptr) {
    return SaveResult::DuplicateModule;
  }

  Entry entry;
  entry.name.assign(serializer.name, name_length); // copy: caller's buffer is borrowed
  entry.version = serializer.version;
  entry.serialize = serializer.serialize;
  entry.payload = serializer.payload;
  modules_.push_back(std::move(entry));
  return SaveResult::Ok;
}

void SaveCoordinator::clear() noexcept {
  modules_.clear();
  generation_ = 0;
  capacity_hint_ = 0;
}

SaveResult SaveCoordinator::capture(FrozenSnapshot& out, Tick tick) {
  if (modules_.empty()) {
    return SaveResult::InvalidArgument;
  }

  // Stage in a local archive: a module that fails halfway must not hand a
  // partially built snapshot to the caller (or to the IO thread).
  Archive archive;
  archive.writing = true;
  // Reuse the caller's previous snapshot buffer: the warm path then avoids
  // freeing/reallocating a multi-megabyte vector on every capture.
  archive.storage = std::move(out.data);
  archive.storage.clear();
  if (archive.storage.capacity() < capacity_hint_) {
    archive.storage.reserve(capacity_hint_);
  }

  std::uint32_t endian = kArchiveEndianTag;
  archive.field(endian);
  auto module_count = static_cast<std::uint32_t>(modules_.size());
  archive.field(module_count);

  for (Entry& entry : modules_) {
    auto name_length = static_cast<std::uint32_t>(entry.name.size());
    archive.field(name_length);
    archive.bytes(entry.name.data(), entry.name.size());
    archive.field(entry.version);
    std::uint32_t module_endian = kArchiveEndianTag;
    archive.field(module_endian);

    // The reader needs the payload length before the payload, but a module
    // writes straight into the shared buffer. Reserve the field and patch it
    // once the module is done: one copy instead of serialize-into-scratch.
    const std::size_t length_offset = archive.storage.size();
    std::uint64_t payload_length = 0;
    archive.field(payload_length);

    const std::size_t payload_start = archive.position;
    entry.serialize(archive, entry.payload);
    if (!archive.ok()) {
      return SaveResult::SerializeFailed;
    }
    payload_length = static_cast<std::uint64_t>(archive.position - payload_start);
    std::memcpy(archive.storage.data() + length_offset, &payload_length, sizeof(payload_length));
  }

  out.data = std::move(archive.storage);
  out.tick = tick;
  out.generation = ++generation_;
  capacity_hint_ = out.data.capacity();
  return SaveResult::Ok;
}

SaveResult SaveCoordinator::restore(const FrozenSnapshot& snapshot) {
  Archive archive;
  archive.writing = false;
  archive.storage = snapshot.data; // caller keeps the snapshot usable
  archive.position = 0;
  return restore_archive(archive);
}

SaveResult SaveCoordinator::restore(FrozenSnapshot&& snapshot) {
  Archive archive;
  archive.writing = false;
  archive.storage = std::move(snapshot.data); // no copy: the load path owns it
  archive.position = 0;
  return restore_archive(archive);
}

SaveResult SaveCoordinator::restore_archive(Archive& archive) {
  if (archive.storage.empty()) {
    return SaveResult::Malformed;
  }

  std::uint32_t endian = 0;
  archive.field(endian);
  if (!archive.ok()) {
    return SaveResult::Malformed;
  }
  if (endian != kArchiveEndianTag) {
    return SaveResult::BadEndian;
  }

  std::uint32_t module_count = 0;
  archive.field(module_count);
  if (!archive.ok() || module_count == 0 || module_count > kMaxSaveModules) {
    return SaveResult::Malformed;
  }

  struct Frame {
    const Entry* entry = nullptr;
    std::size_t offset = 0;
    std::size_t length = 0;
  };

  // Pass 1: validate every frame and every version without calling a module.
  // A mismatch therefore never leaves the simulation half-loaded.
  std::vector<Frame> frames;
  frames.reserve(module_count);
  for (std::uint32_t index = 0; index < module_count; ++index) {
    std::uint32_t name_length = 0;
    archive.field(name_length);
    if (!archive.ok() || name_length == 0 || name_length > kMaxModuleNameLength ||
        !archive.bounds(name_length)) {
      return SaveResult::Malformed;
    }
    std::string name(name_length, '\0');
    archive.bytes(name.data(), name_length);

    std::uint32_t version = 0;
    archive.field(version);
    std::uint32_t module_endian = 0;
    archive.field(module_endian);
    std::uint64_t payload_length = 0;
    archive.field(payload_length);
    if (!archive.ok()) {
      return SaveResult::Malformed;
    }
    if (module_endian != kArchiveEndianTag) {
      return SaveResult::BadEndian;
    }
    const auto stored_length = static_cast<std::size_t>(payload_length);
    if (static_cast<std::uint64_t>(stored_length) != payload_length) {
      return SaveResult::Malformed; // length does not fit the host size_t
    }
    if (!archive.bounds(stored_length)) {
      return SaveResult::Malformed;
    }

    const Entry* entry = find(name);
    if (entry == nullptr) {
      return SaveResult::UnknownModule;
    }
    if (entry->version != version) {
      return SaveResult::VersionMismatch;
    }
    for (const Frame& frame : frames) {
      if (frame.entry == entry) {
        return SaveResult::Malformed; // one payload per module
      }
    }

    frames.push_back(Frame{entry, archive.position, stored_length});
    archive.position += stored_length;
  }

  // Pass 2: replay the modules against their own payload slices.
  for (const Frame& frame : frames) {
    archive.position = frame.offset;
    frame.entry->serialize(archive, frame.entry->payload);
    if (!archive.failed) {
      const std::size_t consumed = archive.position - frame.offset;
      if (consumed > frame.length) {
        // The module read past its slice, into the next frame's header.
        return SaveResult::SerializeFailed;
      }
      // A shorter read is forward compatibility: skip fields a newer payload
      // carries but this reader does not know about.
      archive.position = frame.offset + frame.length;
    } else {
      return SaveResult::SerializeFailed;
    }
  }

  return SaveResult::Ok;
}

} // namespace nd
