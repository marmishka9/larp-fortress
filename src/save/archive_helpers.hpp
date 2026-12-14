#pragma once

// ---------------------------------------------------------------------------
// src/save/archive_helpers.hpp — uniform Archive codecs (M29-SAVE-04).
//
// Zone: src/save/** (AGENTS.md §2).
//
// Modules repeat the same little serialization patterns: a vector of PODs, a
// string with a length cap, an "optional" value. These helpers keep those
// patterns identical across modules and keep the failure contract of
// contracts/core.hpp: an out-of-range value sets Archive::failed (through
// Archive::bytes / Archive::bounds), the function returns false and throws
// nothing. A failed READ never modifies its destination: the result is staged
// in a local and moved in only on success.
//
// Wire format (native integers, the surrounding module payload owns the
// kArchiveEndianTag):
//   string:   u32 length; byte[length]
//   optional: u8 present (0 or 1); value when present
//   vector:   u32 count; element[count]
//   POD:      raw bytes (memcpy) — one bulk copy for the whole vector
//
// T of write_vector/read_vector may be:
//   * a trivially copyable type (bulk bytes, no per-element call);
//   * std::string (each element via write_string/read_string);
//   * std::optional<U> (each element via write_optional/read_optional).
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "contracts/core.hpp"

namespace nd::save {

// Per-element string cap used when a string travels inside a vector or an
// optional; standalone write_string()/read_string() take the cap explicitly.
inline constexpr std::size_t kDefaultMaxStringLength = 1u << 20; // 1 MiB
// Default vector element cap; callers still pass their own max_count.
inline constexpr std::size_t kDefaultMaxVectorCount = 1u << 20;

namespace archive_detail {

template <class T> struct is_optional : std::false_type {};
template <class T> struct is_optional<std::optional<T>> : std::true_type {};

template <class T> bool write_element(Archive& archive, const T& value);
template <class T> bool read_element(Archive& archive, T& value);

} // namespace archive_detail

// Writes `value` as u32 length + raw bytes. Fails (without writing past the
// cap) when `value` is longer than `max_len` or than a u32 length can express.
inline bool write_string(Archive& archive, std::string_view value, std::size_t max_len) {
  if (archive.failed) {
    return false;
  }
  if (value.size() > max_len || value.size() > std::numeric_limits<std::uint32_t>::max()) {
    archive.failed = true;
    return false;
  }
  auto length = static_cast<std::uint32_t>(value.size());
  archive.field(length);
  if (archive.failed) {
    return false;
  }
  if (!value.empty()) {
    archive.bytes(const_cast<char*>(value.data()), value.size());
  }
  return archive.ok();
}

// Reads a string written by write_string(). A length above `max_len`, or one
// that does not fit the remaining bytes, fails before `value` is touched.
inline bool read_string(Archive& archive, std::string& value, std::size_t max_len) {
  if (archive.failed) {
    return false;
  }
  std::uint32_t length = 0;
  archive.field(length);
  if (archive.failed) {
    return false;
  }
  const auto size = static_cast<std::size_t>(length);
  if (size > max_len || !archive.bounds(size)) {
    archive.failed = true;
    return false;
  }
  std::string staged(size, '\0');
  if (size != 0) {
    archive.bytes(staged.data(), size);
    if (archive.failed) {
      return false;
    }
  }
  value = std::move(staged);
  return true;
}

// Writes an optional as a u8 presence tag followed by the value.
template <class T> bool write_optional(Archive& archive, const std::optional<T>& value) {
  if (archive.failed) {
    return false;
  }
  std::uint8_t present = value.has_value() ? 1u : 0u;
  archive.field(present);
  if (archive.failed) {
    return false;
  }
  if (!value.has_value()) {
    return true;
  }
  return archive_detail::write_element(archive, *value);
}

// Reads an optional. Only 0/1 are valid tags; a failed nested read leaves
// `value` unchanged.
template <class T> bool read_optional(Archive& archive, std::optional<T>& value) {
  if (archive.failed) {
    return false;
  }
  std::uint8_t present = 0;
  archive.field(present);
  if (archive.failed) {
    return false;
  }
  if (present > 1u) {
    archive.failed = true;
    return false;
  }
  if (present == 0u) {
    value.reset();
    return true;
  }
  T staged{};
  if (!archive_detail::read_element(archive, staged)) {
    return false;
  }
  value = std::move(staged);
  return true;
}

// Writes `count` followed by the elements. `max_count` is the hard element
// cap; a vector above it fails before any byte is appended.
template <class T>
bool write_vector(Archive& archive, const std::vector<T>& values, std::size_t max_count) {
  if (archive.failed) {
    return false;
  }
  if (values.size() > max_count || values.size() > std::numeric_limits<std::uint32_t>::max()) {
    archive.failed = true;
    return false;
  }
  auto count = static_cast<std::uint32_t>(values.size());
  archive.field(count);
  if (archive.failed) {
    return false;
  }
  if constexpr (std::is_trivially_copyable_v<T>) {
    if (!values.empty()) {
      archive.bytes(const_cast<T*>(values.data()), values.size() * sizeof(T));
    }
  } else {
    for (const T& value : values) {
      if (!archive_detail::write_element(archive, value)) {
        return false;
      }
    }
  }
  return archive.ok();
}

// Reads a vector written by write_vector(). The result is staged locally, so
// a count above `max_count`, a short buffer or a bad element leaves `values`
// unchanged.
template <class T>
bool read_vector(Archive& archive, std::vector<T>& values, std::size_t max_count) {
  if (archive.failed) {
    return false;
  }
  std::uint32_t count = 0;
  archive.field(count);
  if (archive.failed) {
    return false;
  }
  if (count > max_count) {
    archive.failed = true;
    return false;
  }

  if constexpr (std::is_trivially_copyable_v<T>) {
    const std::size_t count_size = static_cast<std::size_t>(count);
    const std::size_t item_bytes = sizeof(T);
    // Keep the multiplication and the allocation bounded by the input buffer.
    if (item_bytes != 0 && count_size > archive.storage.size() / item_bytes) {
      archive.failed = true;
      return false;
    }
    const std::size_t total = count_size * item_bytes;
    if (!archive.bounds(total)) {
      archive.failed = true;
      return false;
    }
    std::vector<T> staged(count_size);
    if (total != 0) {
      archive.bytes(staged.data(), total);
      if (archive.failed) {
        return false;
      }
    }
    values = std::move(staged);
    return true;
  } else {
    std::vector<T> staged;
    for (std::uint32_t index = 0; index < count; ++index) {
      T value{};
      if (!archive_detail::read_element(archive, value)) {
        return false;
      }
      staged.push_back(std::move(value));
    }
    values = std::move(staged);
    return true;
  }
}

namespace archive_detail {

template <class T> bool write_element(Archive& archive, const T& value) {
  if constexpr (std::is_same_v<T, std::string>) {
    return write_string(archive, value, kDefaultMaxStringLength);
  } else if constexpr (is_optional<T>::value) {
    return write_optional(archive, value);
  } else {
    static_assert(std::is_trivially_copyable_v<T>,
                  "archive helpers serialize trivially copyable T, std::string or "
                  "std::optional<T>");
    archive.bytes(const_cast<T*>(&value), sizeof(T));
    return archive.ok();
  }
}

template <class T> bool read_element(Archive& archive, T& value) {
  if constexpr (std::is_same_v<T, std::string>) {
    return read_string(archive, value, kDefaultMaxStringLength);
  } else if constexpr (is_optional<T>::value) {
    return read_optional(archive, value);
  } else {
    static_assert(std::is_trivially_copyable_v<T>,
                  "archive helpers serialize trivially copyable T, std::string or "
                  "std::optional<T>");
    archive.field(value);
    return archive.ok();
  }
}

} // namespace archive_detail

} // namespace nd::save
