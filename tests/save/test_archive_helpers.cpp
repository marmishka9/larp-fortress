// tests/save/test_archive_helpers.cpp — tests for M29-SAVE-04 helpers.
//
// Zone: tests/save/** (AGENTS.md §2). Coverage:
//   * POD / string / optional / vector round-trips (including empty values);
//   * hard caps: max string length and max vector count, on write and read;
//   * a failed read leaves the destination untouched (staging);
//   * truncated buffers and an invalid optional tag fail by value;
//   * a 10 MB POD vector round-trips in under 20 ms in Debug.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "archive_helpers.hpp"
#include "contracts/core.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

struct Vec3 {
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::int32_t z = 0;

  bool operator==(const Vec3& other) const {
    return x == other.x && y == other.y && z == other.z;
  }
};

nd::Archive make_writer() {
  nd::Archive archive;
  archive.writing = true;
  return archive;
}

nd::Archive make_reader(std::vector<std::byte> bytes) {
  nd::Archive archive;
  archive.writing = false;
  archive.storage = std::move(bytes);
  archive.position = 0;
  return archive;
}

} // namespace

TEST_CASE("archive helpers: POD vector round-trip and empty", "[save][archive]") {
  const std::vector<std::uint32_t> values = {0, 1, 0xDEADBEEFu, 0xFFFFFFFFu};
  nd::Archive writer = make_writer();
  REQUIRE(nd::save::write_vector(writer, values, values.size()));
  REQUIRE(writer.ok());
  // u32 count (4 bytes) + one bulk copy of the elements.
  REQUIRE(writer.storage.size() == sizeof(std::uint32_t) + values.size() * sizeof(std::uint32_t));

  std::vector<std::uint32_t> loaded = {99};
  nd::Archive reader = make_reader(writer.storage);
  REQUIRE(nd::save::read_vector(reader, loaded, values.size()));
  REQUIRE(reader.ok());
  REQUIRE(loaded == values);
  REQUIRE(reader.position == reader.storage.size());

  // Empty vector is a valid value; max_count 0 accepts only the empty case.
  nd::Archive empty_writer = make_writer();
  const std::vector<std::uint32_t> empty;
  REQUIRE(nd::save::write_vector(empty_writer, empty, 0));
  REQUIRE(empty_writer.storage.size() == sizeof(std::uint32_t));
  std::vector<std::uint32_t> empty_loaded = {7, 8};
  nd::Archive empty_reader = make_reader(empty_writer.storage);
  REQUIRE(nd::save::read_vector(empty_reader, empty_loaded, 0));
  REQUIRE(empty_loaded.empty());

  // Aggregate with a fixed layout behaves the same (no per-element calls).
  const std::vector<Vec3> points = {{1, 2, 3}, {-4, 5, -6}};
  nd::Archive point_writer = make_writer();
  REQUIRE(nd::save::write_vector(point_writer, points, 8));
  std::vector<Vec3> loaded_points;
  nd::Archive point_reader = make_reader(std::move(point_writer.storage));
  REQUIRE(nd::save::read_vector(point_reader, loaded_points, 8));
  REQUIRE(loaded_points == points);
}

TEST_CASE("archive helpers: vector count limit on write and read", "[save][archive]") {
  const std::vector<std::uint32_t> values = {1, 2, 3};

  // Exactly max_count passes; one below fails before appending anything.
  nd::Archive exact = make_writer();
  REQUIRE(nd::save::write_vector(exact, values, 3));
  nd::Archive too_small = make_writer();
  REQUIRE_FALSE(nd::save::write_vector(too_small, values, 2));
  REQUIRE(too_small.failed);
  REQUIRE(too_small.storage.empty());

  // A stored count above the reader cap fails before allocating or touching
  // the destination.
  nd::Archive count_writer = make_writer();
  std::uint32_t count = 1000;
  count_writer.field(count);
  REQUIRE(count_writer.ok());
  std::vector<std::uint32_t> destination = {11, 22};
  nd::Archive count_reader = make_reader(std::move(count_writer.storage));
  REQUIRE_FALSE(nd::save::read_vector(count_reader, destination, 10));
  REQUIRE(count_reader.failed);
  REQUIRE(destination == std::vector<std::uint32_t>{11, 22});
}

TEST_CASE("archive helpers: string round-trip, empty and max len", "[save][archive]") {
  nd::Archive writer = make_writer();
  REQUIRE(nd::save::write_string(writer, "hello", 16));
  REQUIRE(nd::save::write_string(writer, "", 0));
  REQUIRE(writer.ok());

  std::string first;
  std::string second = "dirty";
  nd::Archive reader = make_reader(writer.storage);
  REQUIRE(nd::save::read_string(reader, first, 16));
  REQUIRE(nd::save::read_string(reader, second, 0));
  REQUIRE(first == "hello");
  REQUIRE(second.empty());

  // Over the cap: fail before writing the length.
  nd::Archive too_long = make_writer();
  REQUIRE_FALSE(nd::save::write_string(too_long, std::string(17, 'x'), 16));
  REQUIRE(too_long.failed);
  REQUIRE(too_long.storage.empty());

  // The reader enforces the cap even though the bytes fit the buffer.
  nd::Archive capped = make_writer();
  REQUIRE(nd::save::write_string(capped, "abcdef", 100));
  std::string untouched = "keep";
  nd::Archive capped_reader = make_reader(std::move(capped.storage));
  REQUIRE_FALSE(nd::save::read_string(capped_reader, untouched, 3));
  REQUIRE(capped_reader.failed);
  REQUIRE(untouched == "keep");
}

TEST_CASE("archive helpers: optional round-trip and invalid tag", "[save][archive]") {
  nd::Archive writer = make_writer();
  REQUIRE(nd::save::write_optional(writer, std::optional<std::uint32_t>{42}));
  REQUIRE(nd::save::write_optional(writer, std::optional<std::uint32_t>{}));
  REQUIRE(nd::save::write_optional(writer, std::optional<std::string>{"cave"}));
  REQUIRE(nd::save::write_optional(writer, std::optional<std::string>{}));
  REQUIRE(writer.ok());

  std::optional<std::uint32_t> some_value = 7;
  std::optional<std::uint32_t> no_value = 7;
  std::optional<std::string> some_text = "dirty";
  std::optional<std::string> no_text = "dirty";
  nd::Archive reader = make_reader(writer.storage);
  REQUIRE(nd::save::read_optional(reader, some_value));
  REQUIRE(nd::save::read_optional(reader, no_value));
  REQUIRE(nd::save::read_optional(reader, some_text));
  REQUIRE(nd::save::read_optional(reader, no_text));
  REQUIRE(some_value == std::optional<std::uint32_t>{42});
  REQUIRE_FALSE(no_value.has_value());
  REQUIRE(some_text == std::optional<std::string>{"cave"});
  REQUIRE_FALSE(no_text.has_value());

  // Only 0/1 are valid presence tags; a larger tag fails and keeps the value.
  nd::Archive bad_tag = make_reader({std::byte{2}});
  std::optional<std::uint32_t> guarded = 9;
  REQUIRE_FALSE(nd::save::read_optional(bad_tag, guarded));
  REQUIRE(bad_tag.failed);
  REQUIRE(guarded == std::optional<std::uint32_t>{9});

  // Present but no value bytes: the nested read fails, the value is unchanged.
  nd::Archive short_value = make_reader({std::byte{1}});
  std::optional<std::uint32_t> short_guarded = 9;
  REQUIRE_FALSE(nd::save::read_optional(short_value, short_guarded));
  REQUIRE(short_value.failed);
  REQUIRE(short_guarded == std::optional<std::uint32_t>{9});
}

TEST_CASE("archive helpers: vectors of strings and optionals", "[save][archive]") {
  const std::vector<std::string> words = {"alpha", "", "gamma delta"};
  nd::Archive word_writer = make_writer();
  REQUIRE(nd::save::write_vector(word_writer, words, 8));
  std::vector<std::string> loaded_words;
  nd::Archive word_reader = make_reader(std::move(word_writer.storage));
  REQUIRE(nd::save::read_vector(word_reader, loaded_words, 8));
  REQUIRE(loaded_words == words);

  const std::vector<std::optional<std::int32_t>> flags = {1, std::nullopt, -5};
  nd::Archive flag_writer = make_writer();
  REQUIRE(nd::save::write_vector(flag_writer, flags, 8));
  std::vector<std::optional<std::int32_t>> loaded_flags;
  nd::Archive flag_reader = make_reader(std::move(flag_writer.storage));
  REQUIRE(nd::save::read_vector(flag_reader, loaded_flags, 8));
  REQUIRE(loaded_flags == flags);
}

TEST_CASE("archive helpers: truncated buffers fail without touching the target",
          "[save][archive]") {
  const std::vector<std::uint32_t> values = {1, 2, 3, 4};
  nd::Archive writer = make_writer();
  REQUIRE(nd::save::write_vector(writer, values, 16));
  std::vector<std::byte> truncated = writer.storage;
  truncated.pop_back();

  std::vector<std::uint32_t> destination = {77, 88};
  nd::Archive reader = make_reader(std::move(truncated));
  REQUIRE_FALSE(nd::save::read_vector(reader, destination, 16));
  REQUIRE(reader.failed);
  REQUIRE(destination == std::vector<std::uint32_t>{77, 88});

  nd::Archive text_writer = make_writer();
  REQUIRE(nd::save::write_string(text_writer, "hello", 16));
  std::vector<std::byte> short_text = text_writer.storage;
  short_text.pop_back();
  std::string text = "keep";
  nd::Archive text_reader = make_reader(std::move(short_text));
  REQUIRE_FALSE(nd::save::read_string(text_reader, text, 16));
  REQUIRE(text_reader.failed);
  REQUIRE(text == "keep");

  // A pre-failed archive is a no-op for every helper.
  nd::Archive failed_archive = make_writer();
  failed_archive.failed = true;
  std::vector<std::uint32_t> ignored = {5};
  REQUIRE_FALSE(nd::save::write_vector(failed_archive, ignored, 16));
  REQUIRE_FALSE(nd::save::read_vector(failed_archive, ignored, 16));
  REQUIRE_FALSE(nd::save::write_string(failed_archive, "x", 16));
  REQUIRE_FALSE(nd::save::write_optional(failed_archive, std::optional<std::uint32_t>{1}));
}

TEST_CASE("archive helpers: 10 MB POD vector round-trip stays under 20 ms", "[save][archive]") {
  constexpr std::size_t kBytes = 10u * 1024u * 1024u;
  const std::size_t count = kBytes / sizeof(std::uint32_t);
  std::vector<std::uint32_t> values(count);
  for (std::size_t index = 0; index < count; ++index) {
    values[index] = static_cast<std::uint32_t>(index * 2654435761u);
  }

  nd::Archive writer = make_writer();
  std::vector<std::uint32_t> loaded;
  const auto start = std::chrono::steady_clock::now();
  REQUIRE(nd::save::write_vector(writer, values, count));
  nd::Archive reader = make_reader(std::move(writer.storage));
  REQUIRE(nd::save::read_vector(reader, loaded, count));
  const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(
                              std::chrono::steady_clock::now() - start)
                              .count();

  std::printf("archive helpers: 10 MB vector round-trip: %lld us\n",
              static_cast<long long>(elapsed_us));
  REQUIRE(writer.ok());
  REQUIRE(reader.ok());
  REQUIRE(loaded.size() == values.size());
  REQUIRE(loaded == values);
#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  REQUIRE(elapsed_us < 150000);
#else
  REQUIRE(elapsed_us < 20000);
#endif
}
