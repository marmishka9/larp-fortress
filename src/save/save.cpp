// src/save/save.cpp — SaveWriter and save module glue (M3-SAVE-02).
//
// Zone: src/save/** (AGENTS.md §2). Implements the asynchronous writer from
// contracts/save.hpp: write() validates and queues a snapshot, flush_async()
// hands it to the IO thread, which writes `header.json + "\n" + body` to
// `<path>.tmp` and renames it over `path`.
//
// The writer owns a copy of the snapshot bytes, so the producer may drop its
// FrozenSnapshot right after write() returns. The IO thread never touches
// World or any module payload: it only serializes the header and writes bytes.

#include "save.hpp"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace nd {

namespace {

void append_json_string(std::string& out, const std::string& value) {
  out.push_back('"');
  for (const char character : value) {
    const auto byte_value = static_cast<unsigned char>(character);
    switch (character) {
    case '"':
      out += "\\\"";
      break;
    case '\\':
      out += "\\\\";
      break;
    case '\b':
      out += "\\b";
      break;
    case '\f':
      out += "\\f";
      break;
    case '\n':
      out += "\\n";
      break;
    case '\r':
      out += "\\r";
      break;
    case '\t':
      out += "\\t";
      break;
    default:
      if (byte_value < 0x20) {
        char escape[7];
        std::snprintf(escape, sizeof(escape), "\\u%04x", static_cast<unsigned>(byte_value));
        out += escape;
      } else {
        out.push_back(character);
      }
      break;
    }
  }
  out.push_back('"');
}

// Writes a save file atomically: the bytes go to `<path>.tmp` in the same
// directory and are renamed over `path` only after a successful close.
SaveStatus write_save_file(const std::filesystem::path& path, const std::string& header_json,
                           const std::vector<std::byte>& body) {
  if (path.empty()) {
    return SaveStatus::InvalidArgument;
  }

  std::filesystem::path temp = path;
  temp += ".tmp";

  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    if (!out) {
      return SaveStatus::IoError;
    }
    out.write(header_json.data(), static_cast<std::streamsize>(header_json.size()));
    out.put('\n');
    if (!body.empty()) {
      out.write(reinterpret_cast<const char*>(body.data()),
                static_cast<std::streamsize>(body.size()));
    }
    out.close();
    if (!out) {
      std::error_code ignored;
      std::filesystem::remove(temp, ignored);
      return SaveStatus::IoError;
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
    return SaveStatus::IoError;
  }
  return SaveStatus::Ok;
}

std::mutex& writer_init_mutex() {
  static std::mutex mutex;
  return mutex;
}

} // namespace

std::string save_header_json(const SaveHeader& header) {
  std::string json;
  json.reserve(192 + header.game_version.size() + header.defs_hash.size() + header.date.size());

  json += "{\"version\":";
  json += std::to_string(header.version);
  json += ",\"seed\":";
  json += std::to_string(header.seed);
  json += ",\"game_version\":";
  append_json_string(json, header.game_version);
  json += ",\"defs_hash\":";
  append_json_string(json, header.defs_hash);
  json += ",\"mods\":[";
  for (std::size_t index = 0; index < header.mods.size(); ++index) {
    if (index != 0) {
      json.push_back(',');
    }
    append_json_string(json, header.mods[index]);
  }
  json += "],\"tick\":";
  json += std::to_string(header.tick);
  json += ",\"date\":";
  append_json_string(json, header.date);
  json += ",\"population\":";
  json += std::to_string(header.population);
  json += "}";
  return json;
}

// Owned state behind the contract handle. `mutex` guards the queue and the
// status; the worker only holds it while moving a job in/out, never while
// writing to disk.
struct SaveWriter::Impl {
  std::mutex mutex;
  std::condition_variable wake;
  std::thread worker;
  SaveHeader header;
  FrozenSnapshot snapshot;
  std::filesystem::path target;
  SaveStatus last_status = SaveStatus::NotReady;
  bool in_flight = false;       // a snapshot is queued or being written
  bool flush_requested = false; // flush_async() set `target`; the worker has not taken it yet
  bool stopping = false;

  Impl() {
    worker = std::thread([this] { run(); });
  }

  ~Impl() {
    {
      std::lock_guard<std::mutex> lock(mutex);
      stopping = true;
    }
    wake.notify_all();
    if (worker.joinable()) {
      worker.join();
    }
  }

  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;

  void run() {
    for (;;) {
      SaveHeader job_header;
      FrozenSnapshot job_snapshot;
      std::filesystem::path job_path;
      {
        std::unique_lock<std::mutex> lock(mutex);
        wake.wait(lock, [this] { return stopping || flush_requested; });
        if (!flush_requested) {
          if (stopping) {
            return; // a queued but never flushed snapshot is discarded
          }
          continue;
        }
        job_header = std::move(header);
        job_snapshot = std::move(snapshot);
        job_path = std::move(target);
        header = SaveHeader{};
        snapshot = FrozenSnapshot{};
        target.clear();
        flush_requested = false;
      }

      SaveStatus status = SaveStatus::InvalidArgument;
      if (!job_path.empty()) {
        status = write_save_file(job_path, save_header_json(job_header), job_snapshot.data);
      }

      {
        std::lock_guard<std::mutex> lock(mutex);
        last_status = status;
        in_flight = false;
      }
    }
  }
};

SaveWriter::~SaveWriter() {
  delete impl;
}

SaveWriter::SaveWriter(SaveWriter&& other) noexcept : impl(other.impl) {
  other.impl = nullptr;
}

SaveWriter& SaveWriter::operator=(SaveWriter&& other) noexcept {
  if (this != &other) {
    delete impl;
    impl = other.impl;
    other.impl = nullptr;
  }
  return *this;
}

SaveStatus SaveWriter::write(const SaveHeader& header, const FrozenSnapshot& snapshot) {
  Impl* state = impl;
  if (state == nullptr) {
    return SaveStatus::NotReady;
  }
  if (header.version != kSaveFormatVersion) {
    return SaveStatus::InvalidArgument;
  }
  if (snapshot.data.empty()) {
    return SaveStatus::InvalidArgument;
  }

  std::lock_guard<std::mutex> lock(state->mutex);
  if (state->in_flight) {
    return SaveStatus::Busy;
  }
  state->header = header;
  state->snapshot = snapshot; // owned copy: the producer may release its buffer
  state->flush_requested = false;
  state->in_flight = true;
  return SaveStatus::Ok;
}

bool SaveWriter::busy() const noexcept {
  // `impl` itself is only changed by move/destruction on the owner thread; the
  // queue state behind it is guarded by Impl::mutex.
  Impl* const state = impl;
  if (state == nullptr) {
    return false;
  }
  std::lock_guard<std::mutex> lock(state->mutex);
  return state->in_flight;
}

void SaveWriter::flush_async(std::filesystem::path path) {
  Impl* state = impl;
  if (state == nullptr) {
    return;
  }

  bool queued = false;
  {
    std::lock_guard<std::mutex> lock(state->mutex);
    if (!state->in_flight || state->flush_requested) {
      return; // nothing queued, or a flush is already on its way
    }
    if (path.empty()) {
      // The contract returns void, so an empty target is reported through
      // writer_last_status() instead of leaving the writer stuck in Busy.
      state->last_status = SaveStatus::InvalidArgument;
      state->in_flight = false;
      state->header = SaveHeader{};
      state->snapshot = FrozenSnapshot{};
      return;
    }
    state->target = std::move(path);
    state->flush_requested = true;
    queued = true;
  }
  if (queued) {
    state->wake.notify_one();
  }
}

SaveStatus writer_start(SaveWriter& writer) noexcept {
  if (writer.impl != nullptr) {
    return SaveStatus::Ok;
  }

  std::lock_guard<std::mutex> lock(writer_init_mutex());
  if (writer.impl == nullptr) {
    try {
      writer.impl = new SaveWriter::Impl();
    } catch (...) {
      // Thread creation failed (resource exhaustion). The writer stays in the
      // NotReady state instead of taking the tick down with an exception.
      writer.impl = nullptr;
      return SaveStatus::NotReady;
    }
  }
  return SaveStatus::Ok;
}

SaveStatus writer_last_status(const SaveWriter& writer) noexcept {
  SaveWriter::Impl* const state = writer.impl;
  if (state == nullptr) {
    return SaveStatus::NotReady;
  }
  std::lock_guard<std::mutex> lock(state->mutex);
  return state->last_status;
}

void register_save() {
  // Nothing global to initialise: the coordinator is owned by the simulation
  // host and SaveWriter by the save system, both outside the registry.
}

} // namespace nd
