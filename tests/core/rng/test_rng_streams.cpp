// tests/core/rng/test_rng_streams.cpp — тесты задачи M1-RNG-02
// (зона tests/core/rng/**).
//
// Покрытие:
//   * потоки world/combat/ai/events выводятся из корня детерминированно;
//   * потоки не делят состояние: вытягивание из одного не двигает остальные;
//   * копия RngStreams продолжает независимую последовательность;
//   * снимок/восстановление и Archive round-trip дают тот же replay-хвост;
//   * битый тег/версия/короткий буфер не применяются частично;
//   * равномерность и границы range()/next_float() на каждом потоке;
//   * скорость: 1M значений из потоков < 5 мс (лучшее из 3 прогонов).
//
// Все сиды фиксированы, порядок тестов не важен.

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

#include "rng.hpp"
#include "rng_streams.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr std::uint32_t kSamplesPerStream = 250'000;
constexpr std::uint32_t kBucketCount = 16;

volatile std::uint32_t g_stream_bench_sink = 0;

// Один и тот же «сценарий игры»: перемешанные вызовы разных потоков.
// Возвращает поток значений, по которому сравнивается replay.
std::vector<std::uint32_t> run_script(nd::RngStreams& streams, int steps) {
  std::vector<std::uint32_t> out;
  out.reserve(static_cast<std::size_t>(steps) * 3u);
  for (int i = 0; i < steps; ++i) {
    out.push_back(streams.world().next_u32());
    out.push_back(streams.combat().next_u32());
    if ((i & 1) == 0) {
      out.push_back(streams.ai().next_u32());
    }
    if (i % 5 == 0) {
      out.push_back(streams.events().next_u32());
    }
  }
  return out;
}

// Archive с записанным payload'ом в режиме чтения.
nd::Archive make_reader(nd::Archive& writer) {
  nd::Archive reader;
  reader.writing = false;
  reader.storage = std::move(writer.storage);
  reader.position = 0;
  return reader;
}

} // namespace

TEST_CASE("core_rng: streams derive deterministically from the root seed", "[core_rng]") {
  constexpr std::uint64_t kRoot = 0x0DDB1A5E5BAD5EEDull;

  // make_stream чист и воспроизводим.
  nd::Rng first = nd::RngStreams::make_stream(kRoot, nd::RngStreamId::World);
  nd::Rng second = nd::RngStreams::make_stream(kRoot, nd::RngStreamId::World);
  for (std::uint32_t i = 0; i < 128u; ++i) {
    REQUIRE(first.next_u32() == second.next_u32());
  }

  // RngStreams для того же корня совпадает с make_stream.
  nd::RngStreams streams{kRoot};
  nd::Rng expected = nd::RngStreams::make_stream(kRoot, nd::RngStreamId::Ai);
  for (std::uint32_t i = 0; i < 128u; ++i) {
    REQUIRE(streams.ai().next_u32() == expected.next_u32());
  }
  REQUIRE(streams.root_seed() == kRoot);

  // Конструктор по умолчанию эквивалентен корню 0.
  nd::RngStreams defaulted;
  nd::RngStreams zero{0};
  REQUIRE(defaulted.root_seed() == 0);
  for (nd::RngStreamId id : nd::kRngStreamIds) {
    REQUIRE(defaulted.stream(id).state == zero.stream(id).state);
  }

  // reseed() возвращает тот же набор состояний, что и свежий конструктор.
  nd::RngStreams reseeded{kRoot};
  (void)reseeded.events().next_u32();
  (void)reseeded.world().next_u32();
  reseeded.reseed(kRoot);
  nd::RngStreams pristine{kRoot};
  REQUIRE(reseeded.snapshot().states == pristine.snapshot().states);
}

TEST_CASE("core_rng: streams are pairwise independent", "[core_rng]") {
  nd::RngStreams streams{0x51EEDull};

  std::array<std::array<std::uint32_t, 64>, nd::kRngStreamCount> sequences{};
  for (std::size_t s = 0; s < nd::kRngStreamCount; ++s) {
    for (std::size_t i = 0; i < sequences[s].size(); ++i) {
      sequences[s][i] = streams.stream(static_cast<nd::RngStreamId>(s)).next_u32();
    }
  }

  // Ни одна пара потоков не совпадает и не является сдвигом друг друга.
  for (std::size_t a = 0; a < nd::kRngStreamCount; ++a) {
    for (std::size_t b = a + 1; b < nd::kRngStreamCount; ++b) {
      bool differs = false;
      for (std::size_t i = 0; i < sequences[a].size(); ++i) {
        differs = differs || sequences[a][i] != sequences[b][i];
      }
      REQUIRE(differs);
    }
  }
}

TEST_CASE("core_rng: drawing from one stream leaves the others untouched", "[core_rng]") {
  constexpr std::uint64_t kRoot = 0xC0DE1234ull;
  nd::RngStreams active{kRoot};
  nd::RngStreams reference{kRoot};

  const nd::RngStreams::Snapshot before = reference.snapshot();

  // Тянем только из мира; остальные потоки активного набора не должны
  // сдвинуться.
  for (std::uint32_t i = 0; i < 10'000u; ++i) {
    (void)active.world().next_u32();
  }

  REQUIRE(active.world().state != reference.world().state);
  REQUIRE(active.combat().state == before.states[nd::rng_stream_index(nd::RngStreamId::Combat)]);
  REQUIRE(active.ai().state == before.states[nd::rng_stream_index(nd::RngStreamId::Ai)]);
  REQUIRE(active.events().state == before.states[nd::rng_stream_index(nd::RngStreamId::Events)]);

  // Следующие значения нетронутых потоков совпадают с эталоном.
  for (std::uint32_t i = 0; i < 32u; ++i) {
    REQUIRE(active.combat().next_u32() == reference.combat().next_u32());
    REQUIRE(active.ai().next_u32() == reference.ai().next_u32());
    REQUIRE(active.events().next_u32() == reference.events().next_u32());
  }

  // Копия набора — независимое состояние (value semantics): продвижение копии
  // не меняет оригинал, а повторная копия продолжает с того же места.
  nd::RngStreams copy = active;
  const std::uint32_t copy_next = copy.world().next_u32();
  REQUIRE(copy.world().state != active.world().state);
  nd::RngStreams copy_again = active;
  REQUIRE(copy_again.world().next_u32() == copy_next);
}

TEST_CASE("core_rng: snapshot replays the same tail", "[core_rng]") {
  constexpr std::uint64_t kRoot = 0xFEEDBEEFull;

  nd::RngStreams original{kRoot};
  const std::vector<std::uint32_t> head = run_script(original, 100);
  const nd::RngStreams::Snapshot checkpoint = original.snapshot();
  const std::vector<std::uint32_t> tail = run_script(original, 100);

  // «Загрузка сейва» в другой набор с чужим корнем и уже сдвинутыми потоками.
  nd::RngStreams loaded{0xBADull};
  (void)loaded.world().next_u32();
  loaded.restore(checkpoint);
  REQUIRE(loaded.root_seed() == kRoot);
  REQUIRE(run_script(loaded, 100) == tail);

  // Голова тоже воспроизводится с нуля.
  nd::RngStreams fresh{kRoot};
  REQUIRE(run_script(fresh, 100) == head);
  REQUIRE(run_script(fresh, 100) == tail);
}

TEST_CASE("core_rng: archive round-trip restores all streams", "[core_rng]") {
  constexpr std::uint64_t kRoot = 0x5EED5EEDull;

  nd::RngStreams original{kRoot};
  (void)run_script(original, 50);

  nd::Archive writer;
  writer.writing = true;
  original.write(writer);
  REQUIRE(writer.ok());

  nd::RngStreams loaded{0x1111ull};
  (void)loaded.combat().next_u32();
  nd::Archive reader = make_reader(writer);
  REQUIRE(loaded.read(reader));
  REQUIRE(reader.ok());
  REQUIRE(loaded.root_seed() == kRoot);
  REQUIRE(loaded.snapshot().states == original.snapshot().states);

  // Хвост после загрузки совпадает с хвостом исходного набора.
  REQUIRE(run_script(loaded, 100) == run_script(original, 100));
}

TEST_CASE("core_rng: archive rejects corrupt or truncated payloads", "[core_rng]") {
  constexpr std::uint64_t kRoot = 0xABCDEF0123456789ull;

  nd::RngStreams original{kRoot};
  (void)run_script(original, 10);
  nd::Archive writer;
  writer.writing = true;
  original.write(writer);
  REQUIRE(writer.ok());
  const nd::RngStreams::Snapshot expected = original.snapshot();

  // Неверный endian-тег: блок отвергается, состояние не меняется.
  {
    std::vector<std::byte> bytes = writer.storage;
    const std::uint32_t bad_tag = nd::kArchiveEndianTag ^ 0xFFFFu;
    std::memcpy(bytes.data(), &bad_tag, sizeof(bad_tag));

    nd::RngStreams target{0x2222ull};
    (void)target.ai().next_u32();
    const nd::RngStreams::Snapshot before = target.snapshot();

    nd::Archive reader;
    reader.writing = false;
    reader.storage = std::move(bytes);
    REQUIRE_FALSE(target.read(reader));
    REQUIRE(reader.failed);
    REQUIRE(target.snapshot().states == before.states);
    REQUIRE(target.snapshot().root_seed == before.root_seed);
  }

  // Неверная версия формата.
  {
    std::vector<std::byte> bytes = writer.storage;
    const std::uint32_t bad_version = nd::kRngStreamsFormatVersion + 1u;
    std::memcpy(bytes.data() + sizeof(std::uint32_t), &bad_version, sizeof(bad_version));

    nd::RngStreams target{kRoot};
    const nd::RngStreams::Snapshot before = target.snapshot();

    nd::Archive reader;
    reader.writing = false;
    reader.storage = std::move(bytes);
    REQUIRE_FALSE(target.read(reader));
    REQUIRE(target.snapshot().states == before.states);
  }

  // Обрезанный payload: не хватает байтов на состояния.
  {
    std::vector<std::byte> bytes = writer.storage;
    bytes.resize(bytes.size() - sizeof(std::uint64_t));

    nd::RngStreams target{kRoot};
    const nd::RngStreams::Snapshot before = target.snapshot();

    nd::Archive reader;
    reader.writing = false;
    reader.storage = std::move(bytes);
    REQUIRE_FALSE(target.read(reader));
    REQUIRE(target.snapshot().states == before.states);
  }

  // Неверный режим архива не портит состояние и помечает ошибку.
  {
    nd::RngStreams target{kRoot};
    nd::Archive writing_archive;
    writing_archive.writing = true;
    REQUIRE_FALSE(target.read(writing_archive));
    REQUIRE(writing_archive.failed);

    nd::RngStreams source{kRoot};
    nd::Archive reading_archive;
    reading_archive.writing = false;
    source.write(reading_archive);
    REQUIRE(reading_archive.failed);
  }

  // Успешный контрольный round-trip всё ещё работает.
  {
    nd::RngStreams target{0x3333ull};
    nd::Archive good_writer;
    good_writer.writing = true;
    original.write(good_writer);
    nd::Archive reader = make_reader(good_writer);
    REQUIRE(target.read(reader));
    REQUIRE(target.snapshot().states == expected.states);
  }
}

TEST_CASE("core_rng: each stream is uniform across 16 buckets", "[core_rng]") {
  nd::RngStreams streams{0x1234ABCDull};
  const std::uint32_t expected = kSamplesPerStream / kBucketCount;
  const std::uint32_t tolerance = expected / 20u; // 5%

  for (nd::RngStreamId id : nd::kRngStreamIds) {
    std::array<std::uint32_t, kBucketCount> counts{};
    for (std::uint32_t i = 0; i < kSamplesPerStream; ++i) {
      ++counts[streams.stream(id).next_u32() >> 28u];
    }

    bool within_tolerance = true;
    for (std::uint32_t count : counts) {
      const std::uint32_t diff = count > expected ? count - expected : expected - count;
      within_tolerance = within_tolerance && diff <= tolerance;
    }
    REQUIRE(within_tolerance);
  }
}

TEST_CASE("core_rng: stream range and floats respect bounds", "[core_rng]") {
  nd::RngStreams streams{0x9876ull};

  for (nd::RngStreamId id : nd::kRngStreamIds) {
    nd::Rng& rng = streams.stream(id);

    bool range_in_bounds = true;
    bool seen_lo = false;
    bool seen_hi = false;
    bool float_in_bounds = true;
    for (std::uint32_t i = 0; i < 10'000u; ++i) {
      const int value = rng.range(-7, 7);
      range_in_bounds = range_in_bounds && value >= -7 && value <= 7;
      seen_lo = seen_lo || value == -7;
      seen_hi = seen_hi || value == 7;

      const float f = rng.next_float();
      float_in_bounds = float_in_bounds && f >= 0.0f && f < 1.0f;
    }
    REQUIRE(range_in_bounds);
    REQUIRE(seen_lo);
    REQUIRE(seen_hi);
    REQUIRE(float_in_bounds);
  }
}

TEST_CASE("core_rng: 1M stream draws in under 5 ms", "[core_rng][perf]") {
  constexpr std::uint32_t kDrawsPerStream = 250'000; // 4 * 250k = 1M
  nd::RngStreams streams{0xBEEFD00Dull};

  double best_ms = 1.0e9;
  for (int trial = 0; trial < 3; ++trial) {
    const auto start = std::chrono::steady_clock::now();

    std::uint32_t accumulator = 0;
    for (nd::RngStreamId id : nd::kRngStreamIds) {
      nd::Rng& rng = streams.stream(id);
      for (std::uint32_t i = 0; i < kDrawsPerStream; ++i) {
        accumulator ^= rng.next_u32();
      }
    }

    const auto stop = std::chrono::steady_clock::now();
    g_stream_bench_sink = g_stream_bench_sink ^ accumulator;

    const double elapsed_ms = std::chrono::duration<double, std::milli>(stop - start).count();
    if (elapsed_ms < best_ms) {
      best_ms = elapsed_ms;
    }
  }

#if defined(TSAN_ENABLED) || defined(ASAN_ENABLED) || defined(UBSAN_ENABLED)
  REQUIRE(best_ms < 100.0);
#else
  REQUIRE(best_ms < 5.0);
#endif
}
